#include "ps2/elf_loader.h"
#include <cstring>

namespace ps2 {

namespace {

constexpr u16 ET_EXEC = 2;
constexpr u16 EM_MIPS = 8;
constexpr u32 PT_LOAD = 1;

struct Elf32Header {
    u8  e_ident[16];
    u16 e_type;
    u16 e_machine;
    u32 e_version;
    u32 e_entry;
    u32 e_phoff;
    u32 e_shoff;
    u32 e_flags;
    u16 e_ehsize;
    u16 e_phentsize;
    u16 e_phnum;
    u16 e_shentsize;
    u16 e_shnum;
    u16 e_shstrndx;
};

struct Elf32ProgramHeader {
    u32 p_type;
    u32 p_offset;
    u32 p_vaddr;
    u32 p_paddr;
    u32 p_filesz;
    u32 p_memsz;
    u32 p_flags;
    u32 p_align;
};

} // namespace

ElfLoadResult ElfLoader::load(const u8* data, std::size_t size, Bus& bus) {
    ElfLoadResult res;
    if (!data || size < sizeof(Elf32Header)) {
        res.error = "Archivo demasiado pequeño para ser un ELF32 válido.";
        return res;
    }

    Elf32Header hdr{};
    std::memcpy(&hdr, data, sizeof(hdr));

    if (hdr.e_ident[0] != 0x7F || hdr.e_ident[1] != 'E' ||
        hdr.e_ident[2] != 'L'  || hdr.e_ident[3] != 'F') {
        res.error = "Cabecera mágica ELF inválida (se esperaba \\x7FELF).";
        return res;
    }
    if (hdr.e_ident[4] != 1) { // ELFCLASS32
        res.error = "Solo se admiten ejecutables ELF32 (PS2 EE).";
        return res;
    }
    if (hdr.e_ident[5] != 1) { // ELFDATA2LSB
        res.error = "Solo se admiten ejecutables ELF little-endian.";
        return res;
    }
    if (hdr.e_type != ET_EXEC) {
        res.error = "El ELF no es un ejecutable (ET_EXEC).";
        return res;
    }
    if (hdr.e_machine != EM_MIPS) {
        res.error = "Arquitectura no compatible (se requiere MIPS / R5900).";
        return res;
    }
    if (hdr.e_phentsize < sizeof(Elf32ProgramHeader)) {
        res.error = "Tamaño de Program Header inválido.";
        return res;
    }

    for (u16 i = 0; i < hdr.e_phnum; ++i) {
        std::size_t ph_off = static_cast<std::size_t>(hdr.e_phoff) +
                             static_cast<std::size_t>(i) * hdr.e_phentsize;
        if (ph_off + sizeof(Elf32ProgramHeader) > size) {
            res.error = "Program Header fuera de los límites del archivo.";
            return res;
        }

        Elf32ProgramHeader ph{};
        std::memcpy(&ph, data + ph_off, sizeof(ph));
        if (ph.p_type != PT_LOAD || ph.p_memsz == 0) continue;

        if (static_cast<std::size_t>(ph.p_offset) + ph.p_filesz > size) {
            res.error = "Segmento PT_LOAD truncado en el archivo ELF.";
            return res;
        }

        u32 dest = Bus::translate_address(ph.p_vaddr);
        if (static_cast<std::size_t>(dest) + ph.p_memsz > EE_RAM_SIZE) {
            res.error = "Segmento PT_LOAD excede los 32 MB de EE RAM.";
            return res;
        }

        // Zero BSS tail then copy file data
        std::memset(bus.ram_data() + dest, 0, ph.p_memsz);
        if (ph.p_filesz > 0) {
            std::memcpy(bus.ram_data() + dest, data + ph.p_offset, ph.p_filesz);
        }

        res.bytes_loaded += ph.p_memsz;
        ++res.segments_loaded;
    }

    if (res.segments_loaded == 0) {
        res.error = "El ELF no contiene segmentos PT_LOAD cargables.";
        return res;
    }

    res.ok = true;
    res.entry_point = hdr.e_entry;
    return res;
}

} // namespace ps2
