#pragma once

#include <windows.h>
#include <string>
#include <vector>
#include <fstream>
#include <thread>
#include <mutex>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "SerialIO.h"

class FileUpload {
public:
    enum class Event {
        None,
        Done,
        Disconnected
    };

    enum class StageResult {
        Ok,
        NotFound,
        IsDirectory,
        Busy,
        Failed
    };

    FileUpload()
        : uploading(false),
          stopRequested(false),
          pendingEvent(Event::None),
          staged(false),
          fileSize(0) {}

    ~FileUpload() {
        Stop();
    }

    void Stop() {
        stopRequested.store(true);
        if (worker.joinable())
            worker.join();
        stopRequested.store(false);
        uploading.store(false);
    }

    void Reset() {
        Stop();
        std::lock_guard<std::mutex> lock(mtx);
        pendingEvent.store(Event::None);
        staged = false;
        localPath.clear();
        fileName.clear();
        fileSize = 0;
    }

    bool IsUploading() const {
        return uploading.load();
    }

    Event PollEvent() {
        return pendingEvent.exchange(Event::None);
    }

    StageResult StageFile(const char* path, uint64_t& outSize, std::string& outName) {
        if (!path || IsUploading())
            return StageResult::Busy;

        DWORD attrs = GetFileAttributesA(path);
        if (attrs == INVALID_FILE_ATTRIBUTES)
            return StageResult::NotFound;
        if (attrs & FILE_ATTRIBUTE_DIRECTORY)
            return StageResult::IsDirectory;

        std::string full(path);
        size_t slash = full.find_last_of("\\/");
        std::string name = (slash == std::string::npos) ? full : full.substr(slash + 1);
        if (name.empty())
            return StageResult::NotFound;

        std::ifstream f(full, std::ios::binary | std::ios::ate);
        if (!f.is_open())
            return StageResult::Failed;
        std::streamoff sz = f.tellg();
        if (sz < 0)
            return StageResult::Failed;
        uint64_t sizeVal = static_cast<uint64_t>(sz);
        f.close();

        {
            std::lock_guard<std::mutex> lock(mtx);
            localPath = full;
            fileName = name;
            fileSize = sizeVal;
            staged = true;
        }

        outSize = sizeVal;
        outName = name;
        return StageResult::Ok;
    }

    bool StartUpload(HANDLE hSerial) {
        if (hSerial == INVALID_HANDLE_VALUE || IsUploading())
            return false;

        {
            std::lock_guard<std::mutex> lock(mtx);
            if (!staged)
                return false;
        }

        if (worker.joinable())
            worker.join();

        stopRequested.store(false);
        pendingEvent.store(Event::None);
        uploading.store(true);
        worker = std::thread(&FileUpload::RunUpload, this, hSerial);
        return true;
    }

private:
    std::atomic<bool> uploading;
    std::atomic<bool> stopRequested;
    std::atomic<Event> pendingEvent;

    mutable std::mutex mtx;
    std::thread worker;

    bool staged;
    std::string localPath;
    std::string fileName;
    uint64_t fileSize;

    void RunUpload(HANDLE hSerial) {
        std::string pathCopy;
        {
            std::lock_guard<std::mutex> lock(mtx);
            pathCopy = localPath;
            staged = false;
        }

        bool disconnected = false;
        SerialIO::SetBlockingTimeouts(hSerial, true);
        PurgeComm(hSerial, PURGE_RXCLEAR | PURGE_TXCLEAR);

        std::ifstream file(pathCopy, std::ios::binary);
        if (!file.is_open()) {
            SerialIO::WriteAll(hSerial, "PUT_ABORT\n", disconnected, stopRequested);
            SerialIO::SetBlockingTimeouts(hSerial, false);
            uploading.store(false);
            if (!stopRequested.load())
                pendingEvent.store(disconnected ? Event::Disconnected : Event::Done);
            return;
        }

        std::vector<unsigned char> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        file.close();

        if (SerialIO::WriteAll(hSerial, "PUT_GO\n", disconnected, stopRequested)) {
            std::string resp;
            if (SerialIO::ReadLine(hSerial, 2500, resp, disconnected, stopRequested) && resp == "__put_ready__") {
                bool transferOk = true;
                const size_t chunkSize = 64;
                char hexPair[3];

                for (size_t offset = 0; offset < data.size() && !stopRequested.load(); offset += chunkSize) {
                    size_t end = offset + chunkSize;
                    if (end > data.size())
                        end = data.size();

                    std::string line;
                    line.reserve((end - offset) * 2 + 1);
                    for (size_t i = offset; i < end; i++) {
                        sprintf(hexPair, "%02x", data[i]);
                        line += hexPair;
                    }
                    line.push_back('\n');

                    if (!SerialIO::WriteAll(hSerial, line, disconnected, stopRequested)) {
                        transferOk = false;
                        break;
                    }

                    std::string ack;
                    if (!SerialIO::ReadLine(hSerial, 2500, ack, disconnected, stopRequested) || ack != "__ack__") {
                        transferOk = false;
                        break;
                    }
                }

                if (transferOk && !stopRequested.load() && !disconnected) {
                    std::string finalResp;
                    SerialIO::ReadLine(hSerial, 3000, finalResp, disconnected, stopRequested);
                }
            }
        }

        SerialIO::SetBlockingTimeouts(hSerial, false);
        uploading.store(false);

        if (stopRequested.load())
            return;

        pendingEvent.store(disconnected ? Event::Disconnected : Event::Done);
    }
};