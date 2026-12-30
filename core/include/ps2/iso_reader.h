#pragma once

#include "ps2/types.h"
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace ps2 {

struct IsoExtractResult {
    bool ok = false;
    std::string volume_id;
    std::string boot_path;
    std::vector<u8> elf_bytes;
    std::string error;
};

// Streaming PlayStation 2 ISO 9660 reader (2048-byte sectors).
// Reads PVD @ sector 16, parses SYSTEM.CNF (BOOT2 = cdrom0:\...), and extracts
// only the bootable ELF executable without loading the entire multi-GB ISO into RAM.
class IsoReader {
public:
    static constexpr std::size_t SECTOR_SIZE = 2048;

    using ReadAtFn = std::function<bool(u64 offset, void* dst, std::size_t len)>;

    // Extract boot ELF from an already-open POSIX file descriptor (Android SAF ParcelFileDescriptor).
    static IsoExtractResult extract_boot_elf_from_fd(int fd);

    // Extract boot ELF from a file path on disk.
    static IsoExtractResult extract_boot_elf_from_file(const std::string& path);

    // Extract boot ELF from an in-memory ISO buffer.
    static IsoExtractResult extract_boot_elf_from_memory(const u8* data, std::size_t size);

    // Generic streaming extractor
    static IsoExtractResult extract_boot_elf(const ReadAtFn& reader, u64 total_size);
};

} // namespace ps2
