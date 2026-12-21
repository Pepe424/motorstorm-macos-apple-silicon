#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <vector>

static struct timespec test_time = {1, 0};

static int test_clock_gettime(clockid_t clock, struct timespec* now) {
    assert(clock == CLOCK_MONOTONIC);
    *now = test_time;
    return 0;
}

#define MOTORSTORM_PLAYER_OPTIONS_SYNC_RUNTIME
#define clock_gettime test_clock_gettime
#include "../player_options_sync.h"
#undef clock_gettime

uint8_t* vm_base;
uint32_t ppu_vm_size;
extern "C" int motorstorm_keyboard_context() { return MAC_KEYBOARD_CONTEXT_PAUSE; }

static std::vector<uint8_t> make_synthetic_autosave(uint32_t motion, uint32_t vibration) {
    std::vector<uint8_t> buf(0x40 + 80, 0);
    std::memcpy(buf.data() + 4, "FORP", 4);
    motorstorm_write_le32(buf.data() + 0x36, 2u); /* 2 chunks */

    // Chunk 0: DLF1 (4 bytes)
    size_t pos = 0x3A;
    std::memcpy(buf.data() + pos, "1FLD", 4);
    motorstorm_write_le32(buf.data() + pos + 4, 1u);
    motorstorm_write_le32(buf.data() + pos + 8, 4u);
    pos += 16;

    // Chunk 1: ITPO ver=12 size=64 (tail 8 bytes = motion, vibration)
    std::memcpy(buf.data() + pos, "ITPO", 4);
    motorstorm_write_le32(buf.data() + pos + 4, 12u);
    motorstorm_write_le32(buf.data() + pos + 8, 64u);
    pos += 12 + 64;
    buf.resize(pos);
    motorstorm_write_le32(buf.data() + pos - 8, motion);
    motorstorm_write_le32(buf.data() + pos - 4, vibration);
    motorstorm_write_be32(buf.data(), motorstorm_crc32(buf.data() + 4, buf.size() - 4));
    return buf;
}

static void expect_save(const std::string& path, const std::vector<uint8_t>& expected) {
    FILE* f = std::fopen(path.c_str(), "rb");
    assert(f);
    std::vector<uint8_t> bytes(expected.size());
    assert(std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size());
    assert(std::fgetc(f) == EOF && !std::ferror(f));
    assert(std::fclose(f) == 0);
    assert(bytes == expected);
    assert(motorstorm_read_be32(bytes.data()) == motorstorm_crc32(bytes.data() + 4, bytes.size() - 4));
}

static void tick() {
    test_time.tv_nsec += 250000000;
    if (test_time.tv_nsec == 1000000000) {
        ++test_time.tv_sec;
        test_time.tv_nsec = 0;
    }
    motorstorm_sync_player_options(false);
}

static void test_persistence() {
    assert(std::getenv("PS3_GAMEDATA_ROOT") && *std::getenv("PS3_GAMEDATA_ROOT"));
    const std::string path = motorstorm_autosave_path();
    const std::string tmp = path + ".tmp";
    constexpr uint32_t options = 0x10000;
    ppu_vm_size = 0x1013B4ECu + 4;
    vm_base = static_cast<uint8_t*>(mmap(nullptr, ppu_vm_size, PROT_READ | PROT_WRITE,
                                         MAP_PRIVATE | MAP_ANON, -1, 0));
    assert(vm_base != MAP_FAILED);
    motorstorm_write_be32(vm_base + 0x1013B4ECu, options);
    motorstorm_write_be32(vm_base + options, 0x100E5840u);
    motorstorm_write_be32(vm_base + options + 0x40, 2u);
    tick();

    motorstorm_write_be32(vm_base + options + 0x2C, 1u);
    assert(motorstorm_write_autosave_options(1, 2) == -1);
    tick();
    assert(vm_base[options + 0x10] == 1u);
    assert(access(path.c_str(), F_OK) == -1);
    const auto original = make_synthetic_autosave(0, 2);
    FILE* f = std::fopen(path.c_str(), "wb");
    assert(f);
    assert(std::fwrite(original.data(), 1, original.size(), f) == original.size());
    assert(std::fclose(f) == 0);

    tick();
    expect_save(path, make_synthetic_autosave(1, 2));
    assert(motorstorm_write_autosave_options(1, 2) == 0);
    std::puts("[PASS] missing autosave retries on next tick with valid CRC");

    for (bool force : {false, true}) {
        const uint32_t previous_motion = force ? 2u : 1u;
        const uint32_t motion = previous_motion + 1u;
        assert(mkdir(tmp.c_str(), 0700) == 0);
        vm_base[options + 0x10] = 0;
        motorstorm_write_be32(vm_base + options + 0x2C, motion);
        tick();
        assert(vm_base[options + 0x10] == 1u);
        expect_save(path, make_synthetic_autosave(previous_motion, 2));
        assert(rmdir(tmp.c_str()) == 0);

        if (force)
            motorstorm_sync_player_options(true);
        else
            tick();
        expect_save(path, make_synthetic_autosave(motion, 2));
        std::puts(force ? "[PASS] temporary write failure preserves original and retries on forced close with valid CRC"
                        : "[PASS] temporary write failure preserves original and retries on next tick with valid CRC");
    }
    assert(munmap(vm_base, ppu_vm_size) == 0);
}

int main() {
    std::vector<uint8_t> buf = make_synthetic_autosave(0u, 2u);
    // Same values -> unchanged (0)
    assert(motorstorm_patch_autosave_options(buf.data(), buf.size(), 0u, 2u) == 0);
    // Out-of-range values rejected (-1)
    assert(motorstorm_patch_autosave_options(buf.data(), buf.size(), 4u, 2u) == -1);
    assert(motorstorm_patch_autosave_options(buf.data(), buf.size(), 1u, 9u) == -1);
    // Valid update -> 1, idempotent -> 0, CRC stays valid, tail updated
    assert(motorstorm_patch_autosave_options(buf.data(), buf.size(), 3u, 1u) == 1);
    assert(motorstorm_patch_autosave_options(buf.data(), buf.size(), 3u, 1u) == 0);
    assert(motorstorm_read_be32(buf.data()) == motorstorm_crc32(buf.data() + 4, buf.size() - 4));
    assert(motorstorm_read_le32(buf.data() + buf.size() - 8) == 3u);
    assert(motorstorm_read_le32(buf.data() + buf.size() - 4) == 1u);

    // Corrupt CRC rejected
    buf[8] ^= 0xFFu;
    assert(motorstorm_patch_autosave_options(buf.data(), buf.size(), 0u, 0u) == -1);

    std::puts("[PASS] player options ITPO parsing and CRC validation");
    test_persistence();
    return 0;
}
