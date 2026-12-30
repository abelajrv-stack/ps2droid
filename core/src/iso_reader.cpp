#include "ps2/iso_reader.h"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <sstream>
#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ps2 {

namespace {

inline u32 read_le32(const u8* p) {
    return static_cast<u32>(p[0]) |
           (static_cast<u32>(p[1]) << 8) |
           (static_cast<u32>(p[2]) << 16) |
           (static_cast<u32>(p[3]) << 24);
}

std::string to_upper_trimmed(std::string s) {
    auto is_space = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && is_space(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && is_space(static_cast<unsigned char>(s.back()))) s.pop_back();
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string strip_iso_version(std::string name) {
    auto semi = name.find(';');
    if (semi != std::string::npos) name.resize(semi);
    return to_upper_trimmed(std::move(name));
}

struct DirEntry {
    std::string name;
    u32 lba = 0;
    u32 size = 0;
    bool is_dir = false;
};

bool list_directory(
    const IsoReader::ReadAtFn& reader, u64 total_size,
    u32 dir_lba, u32 dir_size, std::vector<DirEntry>& out) {
    if (dir_size == 0 || dir_size > 4 * 1024 * 1024) return false;
    u64 offset = static_cast<u64>(dir_lba) * IsoReader::SECTOR_SIZE;
    if (offset + dir_size > total_size) return false;

    std::vector<u8> buf(dir_size);
    if (!reader(offset, buf.data(), dir_size)) return false;

    std::size_t pos = 0;
    while (pos < buf.size()) {
        u8 rec_len = buf[pos];
        if (rec_len == 0) {
            // Skip to next 2048-byte sector boundary
            pos = ((pos / IsoReader::SECTOR_SIZE) + 1) * IsoReader::SECTOR_SIZE;
            continue;
        }
        if (pos + rec_len > buf.size() || rec_len < 34) break;

        u32 lba      = read_le32(&buf[pos + 2]);
        u32 data_len = read_le32(&buf[pos + 10]);
        u8  flags    = buf[pos + 25];
        u8  name_len = buf[pos + 32];

        if (pos + 33 + name_len <= buf.size() && name_len > 0) {
            // Skip "." (0x00) and ".." (0x01)
            if (!(name_len == 1 && (buf[pos + 33] == 0x00 || buf[pos + 33] == 0x01))) {
                std::string raw_name(reinterpret_cast<const char*>(&buf[pos + 33]), name_len);
                DirEntry e;
                e.name = strip_iso_version(raw_name);
                e.lba = lba;
                e.size = data_len;
                e.is_dir = (flags & 0x02u) != 0;
                out.push_back(std::move(e));
            }
        }
        pos += rec_len;
    }
    return true;
}

bool find_entry_by_path(
    const IsoReader::ReadAtFn& reader, u64 total_size,
    u32 root_lba, u32 root_size, const std::string& raw_path, DirEntry& found) {

    std::string clean = raw_path;
    // Strip "cdrom0:" prefix if present
    auto colon = clean.find(':');
    if (colon != std::string::npos) clean = clean.substr(colon + 1);
    std::replace(clean.begin(), clean.end(), '\\', '/');
    while (!clean.empty() && clean.front() == '/') clean.erase(clean.begin());
    clean = strip_iso_version(clean);

    std::vector<std::string> parts;
    std::stringstream ss(clean);
    std::string seg;
    while (std::getline(ss, seg, '/')) {
        if (!seg.empty()) parts.push_back(strip_iso_version(seg));
    }
    if (parts.empty()) return false;

    u32 cur_lba = root_lba;
    u32 cur_size = root_size;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        std::vector<DirEntry> entries;
        if (!list_directory(reader, total_size, cur_lba, cur_size, entries)) return false;

        bool matched = false;
        for (const auto& e : entries) {
            if (e.name == parts[i]) {
                if (i + 1 == parts.size()) {
                    if (e.is_dir) return false;
                    found = e;
                    return true;
                } else {
                    if (!e.is_dir) return false;
                    cur_lba = e.lba;
                    cur_size = e.size;
                    matched = true;
                    break;
                }
            }
        }
        if (!matched) return false;
    }
    return false;
}

std::string parse_boot2_from_system_cnf(const std::string& cnf) {
    std::istringstream iss(cnf);
    std::string line;
    while (std::getline(iss, line)) {
        std::string up = to_upper_trimmed(line);
        if (up.rfind("BOOT2", 0) == 0 || up.rfind("BOOT", 0) == 0) {
            auto eq = up.find('=');
            if (eq != std::string::npos) {
                return to_upper_trimmed(up.substr(eq + 1));
            }
        }
    }
    return "";
}

} // namespace

IsoExtractResult IsoReader::extract_boot_elf(const ReadAtFn& reader, u64 total_size) {
    IsoExtractResult res;
    if (total_size < 17 * SECTOR_SIZE) {
        res.error = "Archivo demasiado pequeño para ser una imagen ISO 9660 válida.";
        return res;
    }

    // Read Primary Volume Descriptor at sector 16 (offset 0x8000)
    u8 pvd[SECTOR_SIZE]{};
    if (!reader(16ULL * SECTOR_SIZE, pvd, SECTOR_SIZE)) {
        res.error = "No se pudo leer el sector 16 (PVD) del archivo ISO.";
        return res;
    }

    if (pvd[0] != 1 || std::memcmp(&pvd[1], "CD001", 5) != 0) {
        res.error = "Cabecera ISO 9660 'CD001' no encontrada (verifica que sea un ISO modo 2048).";
        return res;
    }

    std::string vol(reinterpret_cast<const char*>(&pvd[40]), 32);
    res.volume_id = to_upper_trimmed(vol);

    // Root Directory Record starts at PVD offset 156
    u32 root_lba  = read_le32(&pvd[156 + 2]);
    u32 root_size = read_le32(&pvd[156 + 10]);

    // 1) Try reading SYSTEM.CNF to get BOOT2 path
    DirEntry cnf_entry{};
    DirEntry boot_entry{};
    bool found_boot = false;

    if (find_entry_by_path(reader, total_size, root_lba, root_size, "SYSTEM.CNF", cnf_entry) &&
        cnf_entry.size > 0 && cnf_entry.size <= 64 * 1024) {
        std::string cnf_text(cnf_entry.size, '\0');
        if (reader(static_cast<u64>(cnf_entry.lba) * SECTOR_SIZE, cnf_text.data(), cnf_entry.size)) {
            std::string boot2 = parse_boot2_from_system_cnf(cnf_text);
            if (!boot2.empty() &&
                find_entry_by_path(reader, total_size, root_lba, root_size, boot2, boot_entry)) {
                res.boot_path = boot2;
                found_boot = true;
            }
        }
    }

    // 2) Fallback: find first .ELF file in root directory
    if (!found_boot) {
        std::vector<DirEntry> root_entries;
        list_directory(reader, total_size, root_lba, root_size, root_entries);
        for (const auto& e : root_entries) {
            if (!e.is_dir && e.name.size() >= 4 &&
                e.name.substr(e.name.size() - 4) == ".ELF") {
                boot_entry = e;
                res.boot_path = e.name;
                found_boot = true;
                break;
            }
        }
    }

    if (!found_boot) {
        res.error = "No se encontró SYSTEM.CNF (BOOT2) ni un ejecutable .ELF en la raíz del ISO.";
        return res;
    }

    if (boot_entry.size == 0 || boot_entry.size > EE_RAM_SIZE) {
        res.error = "Ejecutable de arranque inválido o mayor a 32 MB.";
        return res;
    }

    u64 elf_off = static_cast<u64>(boot_entry.lba) * SECTOR_SIZE;
    if (elf_off + boot_entry.size > total_size) {
        res.error = "El ejecutable BOOT2 está truncado en la imagen ISO.";
        return res;
    }

    res.elf_bytes.resize(boot_entry.size);
    if (!reader(elf_off, res.elf_bytes.data(), boot_entry.size)) {
        res.error = "Error leyendo el ejecutable BOOT2 desde el ISO.";
        return res;
    }

    res.ok = true;
    return res;
}

IsoExtractResult IsoReader::extract_boot_elf_from_memory(const u8* data, std::size_t size) {
    if (!data || size == 0) {
        IsoExtractResult r;
        r.error = "Buffer ISO vacío.";
        return r;
    }
    return extract_boot_elf(
        [data, size](u64 offset, void* dst, std::size_t len) -> bool {
            if (offset + len > size) return false;
            std::memcpy(dst, data + offset, len);
            return true;
        },
        size
    );
}

IsoExtractResult IsoReader::extract_boot_elf_from_fd(int fd) {
    IsoExtractResult r;
#if defined(_WIN32)
    (void)fd;
    r.error = "Lectura por descriptor no soportada en Windows.";
    return r;
#else
    if (fd < 0) {
        r.error = "Descriptor de archivo ISO inválido.";
        return r;
    }

    u64 total_size = 0;
    struct stat st {};
    if (fstat(fd, &st) == 0 && st.st_size > 0) {
        total_size = static_cast<u64>(st.st_size);
    } else {
        off_t end_pos = lseek(fd, 0, SEEK_END);
        if (end_pos <= 0) {
            r.error = std::string("No se pudo determinar el tamaño del ISO (") + std::strerror(errno) + ").";
            return r;
        }
        total_size = static_cast<u64>(end_pos);
    }

    return extract_boot_elf(
        [fd, total_size](u64 offset, void* dst, std::size_t len) -> bool {
            if (offset + len > total_size) return false;
            u8* out = static_cast<u8*>(dst);
            std::size_t done = 0;
            while (done < len) {
                off_t cur_off = static_cast<off_t>(offset + done);
                ssize_t n = pread(fd, out + done, len - done, cur_off);
                if (n < 0 && errno == EINTR) continue;
                if (n < 0 && (errno == ESPIPE || errno == EINVAL)) {
                    if (lseek(fd, cur_off, SEEK_SET) < 0) return false;
                    n = read(fd, out + done, len - done);
                }
                if (n <= 0) return false;
                done += static_cast<std::size_t>(n);
            }
            return true;
        },
        total_size
    );
#endif
}

IsoExtractResult IsoReader::extract_boot_elf_from_file(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        IsoExtractResult r;
        r.error = "No se pudo abrir el archivo ISO: " + path;
        return r;
    }
    u64 total_size = static_cast<u64>(ifs.tellg());
    return extract_boot_elf(
        [&ifs, total_size](u64 offset, void* dst, std::size_t len) -> bool {
            if (offset + len > total_size) return false;
            ifs.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
            ifs.read(static_cast<char*>(dst), static_cast<std::streamsize>(len));
            return ifs.good() || ifs.gcount() == static_cast<std::streamsize>(len);
        },
        total_size
    );
}

} // namespace ps2
