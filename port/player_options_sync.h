// Persists in-game MotorStorm PlayerOptions (Motion Sensor & Vibration) to
// AUTOSAVE.DAT so changes made in any options menu -- including the in-race
// Pause menu, where the original PS3 code skips marking PlayerOptions dirty --
// survive restarts.

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static inline uint32_t motorstorm_crc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static inline uint32_t motorstorm_read_le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint32_t motorstorm_read_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static inline void motorstorm_write_le32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static inline void motorstorm_write_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

// Patch motion_sensor (+end-8) and vibration (+end-4) in the ITPO chunk and
// refresh the header big-endian IEEE CRC32.
// Returns 1 if modified, 0 if already matching, -1 if invalid/corrupt.
static inline int motorstorm_patch_autosave_options(uint8_t* data, size_t len,
                                                    uint32_t motion, uint32_t vibration) {
    if (!data || len < 0x40 || motion > 3u || vibration > 3u)
        return -1;
    if (std::memcmp(data + 4, "FORP", 4) != 0)
        return -1;
    const uint32_t stored_crc = motorstorm_read_be32(data);
    if (stored_crc != motorstorm_crc32(data + 4, len - 4))
        return -1;

    const uint32_t n_chunks = motorstorm_read_le32(data + 0x36);
    size_t pos = 0x3A;
    for (uint32_t c = 0; c < n_chunks; ++c) {
        if (len - pos < 12) return -1;
        const uint32_t ver = motorstorm_read_le32(data + pos + 4);
        const uint32_t sz  = motorstorm_read_le32(data + pos + 8);
        if (sz > len - (pos + 12)) return -1;
        const size_t chunk_end = pos + 12 + (size_t)sz;
        if (std::memcmp(data + pos, "ITPO", 4) == 0) {
            if (ver != 12u || sz < 8u) return -1;
            const uint32_t cur_motion    = motorstorm_read_le32(data + chunk_end - 8);
            const uint32_t cur_vibration = motorstorm_read_le32(data + chunk_end - 4);
            if (cur_motion == motion && cur_vibration == vibration)
                return 0;
            motorstorm_write_le32(data + chunk_end - 8, motion);
            motorstorm_write_le32(data + chunk_end - 4, vibration);
            motorstorm_write_be32(data, motorstorm_crc32(data + 4, len - 4));
            return 1;
        }
        pos = chunk_end;
    }
    return -1;
}

#ifdef MOTORSTORM_PLAYER_OPTIONS_SYNC_RUNTIME
#include <string>
#include <time.h>
#include "../vendor/ps3recomp/libs/input/macos_keyboard_map.h"

extern "C" uint8_t* vm_base;
extern "C" uint32_t ppu_vm_size;
extern "C" int motorstorm_keyboard_context();

static inline std::string motorstorm_autosave_path() {
    const char* root = std::getenv("PS3_GAMEDATA_ROOT");
    const char* base = (root && *root) ? root : "./gamedata";
    return std::string(base) + "/dev_hdd0/home/00000001/savedata/BLES00000/AUTOSAVE.DAT";
}

static inline int motorstorm_write_autosave_options(uint32_t motion, uint32_t vibration) {
    const std::string path = motorstorm_autosave_path();
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return -1;
    if (std::fseek(f, 0, SEEK_END) != 0) { std::fclose(f); return -1; }
    const long fsize = std::ftell(f);
    if (fsize <= 0 || fsize > (16L << 20) || std::fseek(f, 0, SEEK_SET) != 0) {
        std::fclose(f);
        return -1;
    }
    std::vector<uint8_t> buf((size_t)fsize);
    if (std::fread(buf.data(), 1, buf.size(), f) != buf.size()) {
        std::fclose(f);
        return -1;
    }
    std::fclose(f);

    const int rc = motorstorm_patch_autosave_options(buf.data(), buf.size(), motion, vibration);
    if (rc <= 0) return rc;

    const std::string tmp = path + ".tmp";
    FILE* out = std::fopen(tmp.c_str(), "wb");
    if (!out) return -1;
    const size_t wrote = std::fwrite(buf.data(), 1, buf.size(), out);
    const int ferr = std::fflush(out);
    const int close_error = std::fclose(out);
    if (wrote != buf.size() || ferr != 0 || close_error != 0 ||
        std::rename(tmp.c_str(), path.c_str()) != 0) {
        std::remove(tmp.c_str());
        return -1;
    }
    return 1;
}

static inline void motorstorm_sync_player_options(bool force) {
    static struct timespec last_poll = {0, 0};
    struct timespec now = {0, 0};
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (!force && last_poll.tv_sec != 0) {
        const int64_t elapsed_ms = (int64_t)(now.tv_sec - last_poll.tv_sec) * 1000LL +
                                   (int64_t)(now.tv_nsec - last_poll.tv_nsec) / 1000000LL;
        if (elapsed_ms < 250) return;
    }
    last_poll = now;

    if (!vm_base) return;
    const int ctx = motorstorm_keyboard_context();
    if (ctx == MAC_KEYBOARD_CONTEXT_UNKNOWN || ctx == MAC_KEYBOARD_CONTEXT_BOOT)
        return;

    const uint64_t limit = ppu_vm_size ? ppu_vm_size : (UINT64_C(1) << 32);
    auto readable = [&](uint64_t addr, uint64_t size) {
        return addr >= 0x10000u && addr <= limit && size <= limit - addr;
    };
    auto read_word = [&](uint64_t addr) -> uint32_t {
        if ((addr & 3u) || !readable(addr, 4u)) return 0;
        uint32_t v = 0;
        std::memcpy(&v, vm_base + addr, sizeof v);
        return __builtin_bswap32(v);
    };

    const uint32_t po = read_word(0x1013B4ECu);
    if (!po || (po & 3u) || !readable(po, 0x54u) || read_word(po) != 0x100E5840u)
        return;

    const uint32_t motion    = read_word((uint64_t)po + 0x2Cu);
    const uint32_t vibration = read_word((uint64_t)po + 0x40u);
    if (motion > 3u || vibration > 3u) return;

    static bool initialized = false;
    static uint32_t last_motion = 0, last_vibration = 0;
    if (!initialized) {
        last_motion = motion;
        last_vibration = vibration;
        initialized = true;
        return;
    }
    if (motion == last_motion && vibration == last_vibration)
        return;

    vm_base[(uint64_t)po + 0x10u] = 1u; /* PlayerOptions::isDirty */
    const int rc = motorstorm_write_autosave_options(motion, vibration);
    if (rc < 0) return;
    last_motion = motion;
    last_vibration = vibration;
    if (rc > 0) {
        std::fprintf(stderr,
            "[options] persisted in-game settings to AUTOSAVE.DAT: motion=%u vibration=%u\n",
            motion, vibration);
    }
}
#endif
