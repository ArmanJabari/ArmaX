#pragma once

#include <cstdint>

static const int             BASE_WIDTH = 320;
static const int             BASE_HEIGHT = 240;
static const int             FB_ROW_BYTES = 40;
static const int             FB_SIZE = 9600;

static const uint8_t         PKT_OUT_PREFIX = 0xF1;
static const uint8_t         PKT_OUT_CHAR = 0x11;
static const uint8_t         PKT_OUT_KEY = 0x12;
static const uint8_t         PKT_OUT_DROP = 0x13;
static const uint8_t         PKT_OUT_SYNC = 0x14;
static const uint8_t         PKT_OUT_FILEINFO = 0x16;
static const uint8_t         PKT_OUT_PATHERR = 0x17;

static const uint8_t         KEY_ENTER = 0x21;
static const uint8_t         KEY_BACKSPACE = 0x22;
static const uint8_t         KEY_TAB = 0x23;
static const uint8_t         KEY_SHIFT_TAB = 0x24;
static const uint8_t         KEY_LEFT = 0x25;
static const uint8_t         KEY_RIGHT = 0x26;
static const uint8_t         KEY_UP = 0x27;
static const uint8_t         KEY_DOWN = 0x28;
static const uint8_t         KEY_HOME = 0x29;
static const uint8_t         KEY_END = 0x2A;
static const uint8_t         KEY_ESC = 0x2B;
static const uint8_t         KEY_PGUP = 0x2C;
static const uint8_t         KEY_PGDN = 0x2D;
static const uint8_t         KEY_DELETE = 0x2E;
static const uint8_t         KEY_WHEEL_UP = 0x2F;
static const uint8_t         KEY_WHEEL_DOWN = 0x30;

static const uint8_t         FRAME_MAGIC1 = 0xAA;
static const uint8_t         FRAME_MAGIC2 = 0x55;
static const uint8_t         FRAME_CMD_DIRTY = 0x01;
static const uint8_t         FRAME_CMD_FULL = 0x02;
static const uint8_t         FRAME_CMD_UPLOAD = 0x03;
static const uint8_t         FRAME_CMD_DOWNLOAD = 0x04;
static const uint8_t         FRAME_CMD_PATH = 0x05;
static const uint8_t         FRAME_CMD_UPDATE = 0x06;
