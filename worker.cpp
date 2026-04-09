#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <queue>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <vector>

using namespace std;

struct ImageData {
    int width;
    int height;
    int max_value;
    vector<unsigned char> pixels;
};

struct Task {
    int start_row;
    int end_row;
};

enum class FilterType {
    Negative,
    Threshold
};

struct FilterConfig {
    FilterType type;
    int low = 0;
    int high = 0;
};

ImageData ReceiveImageDataFromFifo(const string& fifo_path) {
    if (mkfifo(fifo_path.c_str(), 0666) == -1 && errno != EEXIST) {
        throw runtime_error(string("Failed to create FIFO: ") + strerror(errno));
    }

    ifstream fifo(fifo_path, ios::binary);
    if (!fifo) {
        throw runtime_error("Failed to open FIFO.");
    }

    ImageData image;
    fifo.read(reinterpret_cast<char*>(&image.width), sizeof(image.width));
    fifo.read(reinterpret_cast<char*>(&image.height), sizeof(image.height));
    fifo.read(reinterpret_cast<char*>(&image.max_value), sizeof(image.max_value));

    if (!fifo) {
        throw runtime_error("Failed to read image metadata from FIFO.");
    }

    if (image.width <= 0 || image.height <= 0 || image.max_value <= 0 || image.max_value > 255) {
        throw runtime_error("Invalid image metadata received from FIFO.");
    }

    const size_t pixel_count = static_cast<size_t>(image.width) * static_cast<size_t>(image.height);
    image.pixels.resize(pixel_count);
    fifo.read(reinterpret_cast<char*>(image.pixels.data()), image.pixels.size());

    if (!fifo) {
        throw runtime_error("Failed to read image pixels from FIFO.");
    }

    return image;
}

void SaveImageData(const ImageData& image, const string& output_path) {
    ofstream file(output_path, ios::binary);
    if (!file) {
        throw runtime_error("Failed to create output image.");
    }

    file << "P5\n" << image.width << " " << image.height << "\n" << image.max_value << "\n";
    file.write(reinterpret_cast<const char*>(image.pixels.data()), image.pixels.size());

    if (!file) {
        throw runtime_error("Failed to save output image.");
    }
}

unsigned char ApplyFilter(unsigned char pixel, const FilterConfig& filter, int max_value) {
    if (filter.type == FilterType::Negative) {
        return static_cast<unsigned char>(max_value - pixel);
    }

    return (pixel >= filter.low && pixel <= filter.high)
        ? static_cast<unsigned char>(max_value)
        : static_cast<unsigned char>(0);
}

void ProcessImage(ImageData& image, const FilterConfig& filter, int thread_count) {
    queue<Task> tasks;
    mutex tasks_mutex;

    const int chunk_size = max(1, image.height / max(1, thread_count * 2));
    for (int row = 0; row < image.height; row += chunk_size) {
        tasks.push({row, min(image.height, row + chunk_size)});
    }

    auto worker = [&]() {
        while (true) {
            Task task;
            {
                lock_guard<mutex> lock(tasks_mutex);
                if (tasks.empty()) {
                    return;
                }
                task = tasks.front();
                tasks.pop();
            }

            for (int row = task.start_row; row < task.end_row; ++row) {
                const int offset = row * image.width;
                for (int col = 0; col < image.width; ++col) {
                    unsigned char& pixel = image.pixels[offset + col];
                    pixel = ApplyFilter(pixel, filter, image.max_value);
                }
            }
        }
    };

    vector<thread> pool;
    pool.reserve(thread_count);
    for (int i = 0; i < thread_count; ++i) {
        pool.emplace_back(worker);
    }

    for (thread& thread : pool) {
        thread.join();
    }
}

int main(int argc, char* argv[]) {
    try {
        if (argc < 3) {
            cerr << "Usage:\n";
            cerr << argv[0] << " output.pgm negative [threads] [fifo_path]\n";
            cerr << argv[0] << " output.pgm threshold low high [threads] [fifo_path]\n";
            return 1;
        }

        const string output_path = argv[1];
        const string filter_name = argv[2];
        const string default_fifo_path = "/tmp/imgpipe";

        FilterConfig filter;
        int next_arg = 3;

        if (filter_name == "negative") {
            filter.type = FilterType::Negative;
        } else if (filter_name == "threshold") {
            if (argc < 5) {
                throw runtime_error("Threshold filter requires low and high values.");
            }
            filter.type = FilterType::Threshold;
            filter.low = stoi(argv[3]);
            filter.high = stoi(argv[4]);
            if (filter.low > filter.high) {
                swap(filter.low, filter.high);
            }
            next_arg = 5;
        } else {
            throw runtime_error("Unknown filter. Use 'negative' or 'threshold'.");
        }

        int thread_count = static_cast<int>(thread::hardware_concurrency());
        if (thread_count <= 0) {
            thread_count = 4;
        }

        string fifo_path = default_fifo_path;
        if (argc > next_arg) {
            thread_count = max(1, stoi(argv[next_arg]));
            ++next_arg;
        }
        if (argc > next_arg) {
            fifo_path = argv[next_arg];
        }

        ImageData image = ReceiveImageDataFromFifo(fifo_path);
        ProcessImage(image, filter, thread_count);
        SaveImageData(image, output_path);
        return 0;
    } catch (const exception& error) {
        cerr << error.what() << '\n';
        return 1;
    }
}
