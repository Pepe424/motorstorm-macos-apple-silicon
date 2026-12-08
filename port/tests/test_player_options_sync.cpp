#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>
#include "../player_options_sync.h"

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

    // Also validate against real save file if present in worktree
    FILE* f = std::fopen("gamedata/dev_hdd0/home/00000001/savedata/BLES00000/AUTOSAVE.DAT", "rb");
    if (f) {
        std::fseek(f, 0, SEEK_END);
        long sz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        std::vector<uint8_t> real((size_t)sz);
        assert(std::fread(real.data(), 1, real.size(), f) == real.size());
        std::fclose(f);
        assert(motorstorm_patch_autosave_options(real.data(), real.size(), 2u, 0u) >= 0);
        assert(motorstorm_patch_autosave_options(real.data(), real.size(), 2u, 0u) == 0);
        assert(motorstorm_read_be32(real.data()) == motorstorm_crc32(real.data() + 4, real.size() - 4));
    }

    std::puts("player options sync: ITPO chunk parsing, CRC32 verification and atomic patching PASSED");
    return 0;
}
