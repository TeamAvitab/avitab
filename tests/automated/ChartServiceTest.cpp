// This file is part of the Avitab project. See the README and LICENSE for details.

#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <curl/curl.h>
#include "charts/ChartService.h"
#include "Logger.h"

namespace {

void require(bool condition, const std::string &message) {
    if (!condition) throw std::runtime_error(message);
}

struct TestDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("avitab-chart-service-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    TestDirectory() {
        require(std::filesystem::create_directory(path), "Could not create test directory");
    }
    ~TestDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

void writeFile(const std::filesystem::path &path, const std::string &contents) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path);
    file << contents;
    require(file.good(), "Could not write fixture " + path.string());
}

std::string readFile(const std::filesystem::path &path) {
    std::ifstream file(path);
    require(file.good(), "Could not read " + path.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void checkWorker(apis::ChartService &service) {
    auto completed = std::make_shared<std::promise<int>>();
    auto result = completed->get_future();
    auto call = std::make_shared<apis::APICall<int>>([] { return 42; });
    call->andThen([completed](std::future<int> value) { completed->set_value(value.get()); });
    service.submitCall(call);
    require(result.wait_for(std::chrono::seconds(5)) == std::future_status::ready,
        "API worker did not execute queued work");
    require(result.get() == 42, "Unexpected API result");
    // stop() must join the worker and remain safe when the destructor calls it again.
    service.stop();
}

void runTest(const std::string &mode) {
    TestDirectory directory;
    const auto calibration = directory.path / "MapTiles" / "Mercator" / "Calibration";
    const std::string hash(64, 'a');
    const auto valid = "{\"calibration\":{\"hash\":\"" + hash + "\"}}";

    if (mode == "directory-error") {
        // An existing regular file makes directory_iterator throw, even when
        // the tests run with elevated permissions. No API thread may be left
        // joinable while this constructor failure unwinds.
        writeFile(calibration, "not a directory");
        bool caught = false;
        try {
            apis::ChartService service(directory.path, {});
        } catch (const std::filesystem::filesystem_error &) {
            caught = true;
        }
        require(caught, "Expected a recoverable filesystem exception");
        return;
    }

    const bool malformed = mode == "malformed-json" || mode == "mixed";
    const bool wrongType = mode == "invalid-hash-type" || mode == "mixed";
    if (malformed) writeFile(calibration / "broken.json", "{\"calibration\":");
    if (wrongType) writeFile(calibration / "wrong-type.json", "{\"calibration\":{\"hash\":42}}");
    if (mode == "mixed") {
        writeFile(calibration / "nested" / "empty.json", "");
        writeFile(calibration / "nested" / "primitive.json", "null");
        writeFile(calibration / "no-hash.json", "{}");
        writeFile(calibration / "short-hash.json", "{\"calibration\":{\"hash\":\"short\"}}");
    }
    if (mode != "missing-directory") writeFile(calibration / "nested" / "valid.json", valid);

    // Empty remote URL list and a fresh provider cache keep the test offline.
    apis::ChartService service(directory.path, {});
    require(service.getCalibrationMetadataForHash(hash) == (mode == "missing-directory" ? "" : valid),
        "Valid calibration was not indexed correctly");
    require(service.getCalibrationMetadataForHash(std::string(64, 'b')).empty(),
        "Unknown hash unexpectedly matched");
    checkWorker(service);

    const auto log = readFile(std::filesystem::current_path() / "AviTab.log");
    if (malformed) require(log.find((calibration / "broken.json").string()) != std::string::npos,
        "Malformed JSON diagnostic did not identify the file");
    if (wrongType) require(log.find((calibration / "wrong-type.json").string()) != std::string::npos,
        "Hash type diagnostic did not identify the file");
    if (mode == "mixed") {
        require(log.find((calibration / "nested" / "empty.json").string()) != std::string::npos,
            "Empty JSON diagnostic did not identify the file");
        require(log.find((calibration / "nested" / "primitive.json").string()) != std::string::npos,
            "Primitive JSON diagnostic did not identify the file");
    }
}

} // namespace

int main(int argc, char **argv) {
    // Report the original joinable-thread regression as a normal failing test,
    // without generating an OS crash report or an interactive crash dialog.
    std::set_terminate([] { std::_Exit(86); });
    if (argc != 2) return 2;
    if (curl_global_init(CURL_GLOBAL_ALL) != CURLE_OK) return 2;
    logger::init(std::filesystem::current_path());
    int status = 0;
    try {
        runTest(argv[1]);
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        status = 1;
    }
    curl_global_cleanup();
    return status;
}
