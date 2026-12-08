#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

enum class RomError { None, NotFound, Unreadable, NoRomInZip, Unsupported, TooBig };

struct Rom {
    std::vector<uint8_t> data;
    std::string innerName;  // entry name when loaded from an archive, empty otherwise
};

// .nes is read whole; for .zip and .7z the first .nes entry in archive order.
// Limits, checked before reading: 8 MiB for the ROM (the largest NES ROM is about 1 MiB)
// and 16 MiB for an archive; bigger gives TooBig. The iNES header stays for FCEUmm.
std::variant<Rom, RomError> loadRom(const std::string& path);
