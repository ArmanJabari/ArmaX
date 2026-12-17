#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

#include "Protocol.h"

class FrameParser {
public:
    enum class Event {
        None,
        UploadRequested,
        DownloadRequested,
        DownloadInvalid,
        PathRequested,
        PathInvalid,
        UpdateRequested
    };

    FrameParser()
        : state(State::WaitMagic1),
          dirty(true),
          dirtyLeft(0),
          rowIndex(0),
          bytePos(0),
          spinnerX(8),
          spinnerY(8),
          downloadSize(0) {
        uploadBuf[0] = 0;
        uploadBuf[1] = 0;
        uploadBuf[2] = 0;
        ClearFramebuffer();
    }

    void Reset() {
        state = State::WaitMagic1;
        dirtyLeft = 0;
        rowIndex = 0;
        bytePos = 0;
        downloadLine.clear();
        pathLine.clear();
    }

    void ClearFramebuffer() {
        memset(framebuffer, 0, sizeof(framebuffer));
        dirty = true;
    }

    const uint8_t* Framebuffer() const { return framebuffer; }
    bool IsDirty() const { return dirty; }
    void MarkDirty() { dirty = true; }
    void ClearDirty() { dirty = false; }

    int SpinnerX() const { return spinnerX; }
    int SpinnerY() const { return spinnerY; }
    const std::string& DownloadName() const { return downloadName; }
    uint64_t DownloadSize() const { return downloadSize; }
    const std::string& PathText() const { return pathText; }

    Event Feed(uint8_t b) {
        switch (state) {
            case State::WaitMagic1:
                if (b == FRAME_MAGIC1)
                    state = State::WaitMagic2;
                break;
            case State::WaitMagic2:
                if (b == FRAME_MAGIC2)
                    state = State::WaitCmd;
                else if (b != FRAME_MAGIC1)
                    state = State::WaitMagic1;
                break;
            case State::WaitCmd:
                if (b == FRAME_CMD_DIRTY) {
                    state = State::DirtyCount;
                } else if (b == FRAME_CMD_FULL) {
                    bytePos = 0;
                    state = State::FullFrameData;
                } else if (b == FRAME_CMD_UPLOAD) {
                    bytePos = 0;
                    state = State::UploadPos;
                } else if (b == FRAME_CMD_DOWNLOAD) {
                    bytePos = 0;
                    downloadLine.clear();
                    state = State::DownloadInfo;
                } else if (b == FRAME_CMD_PATH) {
                    pathLine.clear();
                    state = State::PathLine;
                } else if (b == FRAME_CMD_UPDATE) {
                    state = State::WaitMagic1;
                    return Event::UpdateRequested;
                } else {
                    state = (b == FRAME_MAGIC1) ? State::WaitMagic2 : State::WaitMagic1;
                }
                break;
            case State::DirtyCount:
                if (b == 0 || b > BASE_HEIGHT) {
                    state = State::WaitMagic1;
                } else {
                    dirtyLeft = b;
                    state = State::DirtyRowIndex;
                }
                break;
            case State::DirtyRowIndex:
                rowIndex = b;
                bytePos = 0;
                state = State::DirtyRowData;
                break;
            case State::DirtyRowData:
                if (rowIndex < BASE_HEIGHT)
                    framebuffer[rowIndex * FB_ROW_BYTES + bytePos] = b;
                bytePos++;
                if (bytePos >= FB_ROW_BYTES) {
                    dirty = true;
                    dirtyLeft--;
                    state = (dirtyLeft > 0) ? State::DirtyRowIndex : State::WaitMagic1;
                }
                break;
            case State::FullFrameData:
                framebuffer[bytePos++] = b;
                if (bytePos >= FB_SIZE) {
                    dirty = true;
                    state = State::WaitMagic1;
                }
                break;
            case State::UploadPos:
                uploadBuf[bytePos++] = b;
                if (bytePos >= 3) {
                    SetSpinnerFromBuf();
                    state = State::WaitMagic1;
                    return Event::UploadRequested;
                }
                break;
            case State::DownloadInfo:
                if (bytePos < 3) {
                    uploadBuf[bytePos++] = b;
                } else if (b == '\n') {
                    SetSpinnerFromBuf();
                    state = State::WaitMagic1;

                    size_t sp = downloadLine.find(' ');
                    bool valid = false;
                    uint64_t dlSize = 0;
                    std::string dlName;
                    if (sp != std::string::npos) {
                        std::string szStr = downloadLine.substr(0, sp);
                        dlName = downloadLine.substr(sp + 1);
                        if (!szStr.empty() && !dlName.empty()) {
                            char* endPtr = nullptr;
                            dlSize = strtoull(szStr.c_str(), &endPtr, 10);
                            if (endPtr == szStr.c_str() + szStr.size())
                                valid = true;
                        }
                    }
                    downloadLine.clear();

                    if (valid) {
                        downloadSize = dlSize;
                        downloadName = dlName;
                        return Event::DownloadRequested;
                    }
                    return Event::DownloadInvalid;
                } else if (b != '\r') {
                    if (downloadLine.size() < 260) {
                        downloadLine.push_back((char)b);
                    } else {
                        downloadLine.clear();
                        state = State::WaitMagic1;
                        return Event::DownloadInvalid;
                    }
                }
                break;
            case State::PathLine:
                if (b == '\n') {
                    state = State::WaitMagic1;
                    pathText = pathLine;
                    pathLine.clear();
                    return pathText.empty() ? Event::PathInvalid : Event::PathRequested;
                } else if (b != '\r') {
                    if (pathLine.size() < 260) {
                        pathLine.push_back((char)b);
                    } else {
                        pathLine.clear();
                        state = State::WaitMagic1;
                        return Event::PathInvalid;
                    }
                }
                break;
        }
        return Event::None;
    }

private:
    enum class State {
        WaitMagic1,
        WaitMagic2,
        WaitCmd,
        DirtyCount,
        DirtyRowIndex,
        DirtyRowData,
        FullFrameData,
        UploadPos,
        DownloadInfo,
        PathLine
    };

    void SetSpinnerFromBuf() {
        spinnerX = (int)uploadBuf[0] | ((int)uploadBuf[1] << 8);
        spinnerY = (int)uploadBuf[2];
    }

    State state;
    bool dirty;
    int dirtyLeft;
    int rowIndex;
    int bytePos;
    uint8_t uploadBuf[3];
    int spinnerX;
    int spinnerY;
    std::string downloadLine;
    std::string downloadName;
    uint64_t downloadSize;
    std::string pathLine;
    std::string pathText;
    uint8_t framebuffer[FB_SIZE];
};
