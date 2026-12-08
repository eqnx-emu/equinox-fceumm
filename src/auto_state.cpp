#include "auto_state.hpp"

#include <algorithm>
#include <cstring>

#include "file_io.hpp"

namespace {

constexpr char kMagic[8] = {'E', 'Q', 'X', 'A', 'U', 'T', 'O', '1'};

struct Header {
    char magic[8];
    uint64_t saveId;
    uint64_t stateId;
};

uint64_t idOf(std::span<const uint8_t> d) {
    uint64_t h = 1469598103934665603ull;  // FNV-1a
    for (uint8_t b : d) h = (h ^ b) * 1099511628211ull;
    return h;
}

}  // namespace

uint64_t saveFileId(const std::string& path, size_t size) {
    const auto save = readFileWithRecovery(path, size ? std::optional<size_t>(size) : std::nullopt);
    return save ? idOf(*save) : 0;
}

std::vector<uint8_t> packAutoState(std::span<const uint8_t> state, uint64_t saveId) {
    Header header{{}, saveId, idOf(state)};
    std::copy(std::begin(kMagic), std::end(kMagic), header.magic);
    std::vector<uint8_t> file(sizeof header + state.size());
    std::memcpy(file.data(), &header, sizeof header);
    std::copy(state.begin(), state.end(), file.begin() + sizeof header);
    return file;
}

std::optional<std::vector<uint8_t>> unpackAutoState(std::span<const uint8_t> file, uint64_t saveId) {
    Header header;
    if (file.size() <= sizeof header) return std::nullopt;
    std::memcpy(&header, file.data(), sizeof header);
    const auto state = file.subspan(sizeof header);
    if (!std::equal(std::begin(kMagic), std::end(kMagic), header.magic) || header.saveId != saveId ||
        header.stateId != idOf(state))
        return std::nullopt;
    return std::vector<uint8_t>(state.begin(), state.end());
}
