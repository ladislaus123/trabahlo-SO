#include <cerrno>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <vector>

using namespace std;

struct ImageData {
    int width;
    int height;
    int max_value;
    vector<unsigned char> pixels;
};

static void SkipComments(istream& file) {
    file >> ws;
    while (file.peek() == '#') {
        string line;
        getline(file, line);
        file >> ws;
    }
}

ImageData ReadImageData(const string& img) {
    ifstream file(img, ios::binary);
    if (!file) {
        throw runtime_error("Failed to open image file.");
    }

    string magic;
    file >> magic;
    if (magic != "P5") {
        throw runtime_error("Input image must be a PGM (P5) file.");
    }

    ImageData image;
    SkipComments(file);
    file >> image.width;
    SkipComments(file);
    file >> image.height;
    SkipComments(file);
    file >> image.max_value;

    if (image.max_value > 255) {
        throw runtime_error("Only 8-bit PGM files are supported.");
    }

    file.get();

    image.pixels.resize(image.width * image.height);
    file.read(reinterpret_cast<char*>(image.pixels.data()), image.pixels.size());

    if (!file) {
        throw runtime_error("Failed to read image data.");
    }

    return image;
}

void TransmitImageDataToFifo(const ImageData& image, const string& fifo_path) {
    ofstream fifo(fifo_path, ios::binary);
    if (!fifo) {
        throw runtime_error("Failed to open FIFO.");
    }

    fifo.write(reinterpret_cast<const char*>(&image.width), sizeof(image.width));
    fifo.write(reinterpret_cast<const char*>(&image.height), sizeof(image.height));
    fifo.write(reinterpret_cast<const char*>(&image.max_value), sizeof(image.max_value));

    if (!image.pixels.empty()) {
        fifo.write(reinterpret_cast<const char*>(image.pixels.data()), image.pixels.size());
    }

    if (!fifo) {
        throw runtime_error("Failed to write image data to FIFO.");
    }
}

int main(int argc, char* argv[]) {
    try {
        if (argc < 2) {
            cerr << "Usage: " << argv[0] << " input.pgm [fifo_path]\n";
            return 1;
        }

        const string input_path = argv[1];
        const string fifo_path = (argc > 2) ? argv[2] : "/tmp/imgpipe";

        if (mkfifo(fifo_path.c_str(), 0666) == -1 && errno != EEXIST) {
            throw runtime_error(string("Failed to create FIFO: ") + strerror(errno));
        }

        ImageData image = ReadImageData(input_path);
        TransmitImageDataToFifo(image, fifo_path);
        return 0;
    } catch (const exception& error) {
        cerr << error.what() << '\n';
        return 1;
    }
}
