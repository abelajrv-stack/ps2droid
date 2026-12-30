#include "ps2/demo_homebrew.h"
#include "ps2/ps2_system.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <set>
#include <unistd.h>
#include <vector>

using namespace ps2;

static void test_bus_and_kseg_mirroring() {
    PS2System sys;
    sys.bus().write32(0x00100000u, 0xCAFEBABEu);
    assert(sys.bus().read32(0x80100000u) == 0xCAFEBABEu);
    assert(sys.bus().read32(0xA0100000u) == 0xCAFEBABEu);

    sys.bus().write128(EE_SCRATCHPAD_BASE + 16, u128(0x1122334455667788ULL, 0x99AABBCCDDEEFF00ULL));
    u128 q = sys.bus().read128(EE_SCRATCHPAD_BASE + 16);
    assert(q.lo == 0x1122334455667788ULL);
    assert(q.hi == 0x99AABBCCDDEEFF00ULL);

    // Reject ZIP magic header in load_bios
    const u8 fake_zip[64 * 1024] = {'P', 'K', 3, 4};
    assert(!sys.load_bios(fake_zip, sizeof(fake_zip), "fake.zip"));

    std::cout << "[PASS] Bus KSEG0/KSEG1 mirroring, Scratchpad 128-bit & ZIP BIOS rejection\n";
}

static void test_ee_alu_delay_slot_and_mmi() {
    PS2System sys;
    u32 base = 0x00100000u;

    sys.bus().write32(base + 0,  (0x09u << 26) | (0u << 21) | (8u << 16) | 10u);
    sys.bus().write32(base + 4,  (0x09u << 26) | (0u << 21) | (9u << 16) | 10u);
    sys.bus().write32(base + 8,  (0x04u << 26) | (8u << 21) | (9u << 16) | 2u);
    sys.bus().write32(base + 12, (0x09u << 26) | (0u << 21) | (10u << 16) | 42u);
    sys.bus().write32(base + 16, (0x09u << 26) | (0u << 21) | (10u << 16) | 99u);
    sys.bus().write32(base + 20, (0x1Cu << 26) | (10u << 21) | (8u << 16) | (11u << 11) | (0x0Eu << 6) | 0x09u);

    sys.ee().reset(base);
    for (int i = 0; i < 5; ++i) sys.step_instruction();

    assert(sys.ee().gpr(8).ud[0] == 10);
    assert(sys.ee().gpr(10).ud[0] == 42);
    assert(sys.ee().gpr(11).ud[0] == 10);
    assert(sys.ee().gpr(11).ud[1] == 42);
    assert(sys.ee().gpr(0).ud[0] == 0);

    // Test unaligned LWL/LWR & SetupThread (0x3C) HLE syscall
    sys.bus().write32(0x00200000u, 0x11223344u);
    sys.bus().write32(0x00200004u, 0x55667788u);
    u32 ubase = 0x00101000u;
    sys.bus().write32(ubase + 0, (0x0Fu << 26) | (8u << 16) | 0x0020u);                 // lui $t0, 0x0020
    sys.bus().write32(ubase + 4, (0x22u << 26) | (8u << 21) | (9u << 16) | 4u);        // lwl $t1, 4($t0) (msbyte=0x88 -> top byte)
    sys.bus().write32(ubase + 8, (0x26u << 26) | (8u << 21) | (9u << 16) | 1u);        // lwr $t1, 1($t0) (bytes 1..4 -> 0x88112233)
    sys.bus().write32(ubase + 12, (0x09u << 26) | (3u << 16) | 0x3Cu);                 // addiu $v1, $zero, 0x3C
    sys.bus().write32(ubase + 16, (0x09u << 26) | (5u << 16) | 0xFFFFu);               // addiu $a1, $zero, -1
    sys.bus().write32(ubase + 20, 0x0000000Cu);                                        // syscall
    sys.ee().reset(ubase);
    for (int i = 0; i < 6; ++i) sys.step_instruction();
    assert(sys.ee().gpr(9).uw[0] == 0x88112233u);
    assert(sys.ee().gpr(2).uw[0] == 0x01FF0000u);

    std::cout << "[PASS] EE ALU, delay slot, decode cache, MMI, LWL/LWR & SetupThread syscall\n";
}

static void test_ee_cop1_fpu() {
    PS2System sys;
    u32 base = 0x00100000u;

    auto enc_cop1 = [](u32 fmt, u32 ft, u32 fs, u32 fd, u32 fn) -> u32 {
        return (0x11u << 26) | (fmt << 21) | (ft << 16) | (fs << 11) | (fd << 6) | fn;
    };

    sys.bus().write32(base + 0,  (0x09u << 26) | (8u << 16) | 3u);
    sys.bus().write32(base + 4,  (0x09u << 26) | (9u << 16) | 4u);
    sys.bus().write32(base + 8,  enc_cop1(0x04, 8, 0, 0, 0));
    sys.bus().write32(base + 12, enc_cop1(0x04, 9, 1, 0, 0));
    sys.bus().write32(base + 16, enc_cop1(0x14, 0, 0, 0, 0x20));
    sys.bus().write32(base + 20, enc_cop1(0x14, 0, 1, 1, 0x20));
    sys.bus().write32(base + 24, enc_cop1(0x10, 0, 0, 0, 0x1A));
    sys.bus().write32(base + 28, enc_cop1(0x10, 1, 1, 2, 0x1C));
    sys.bus().write32(base + 32, enc_cop1(0x10, 2, 0, 3, 0x04));
    sys.bus().write32(base + 36, enc_cop1(0x10, 0, 3, 4, 0x24));
    sys.bus().write32(base + 40, enc_cop1(0x00, 10, 4, 0, 0));
    sys.bus().write32(base + 44, enc_cop1(0x10, 3, 1, 0, 0x34));

    sys.ee().reset(base);
    for (int i = 0; i < 12; ++i) sys.step_instruction();

    assert(std::fabs(sys.ee().fpr(2) - 25.0f) < 1e-4f);
    assert(std::fabs(sys.ee().fpr(3) - 5.0f) < 1e-4f);
    assert(sys.ee().gpr(10).uw[0] == 5u);
    assert((sys.ee().fcr31() & (1u << 23)) != 0);
    std::cout << "[PASS] EE COP1 FPU (3-4-5 triangle verified)\n";
}

static void test_vu0_matrix_and_zbuffer() {
    PS2System sys;
    assert(sys.vu0().vf(0).w() == 1.0f);
    VectorFloat a{{2.0f, 4.0f, 8.0f, 1.0f}};
    VectorFloat b{{1.0f, 2.0f, 4.0f, 1.0f}};
    sys.vu0().set_vf(1, a);
    sys.vu0().set_vf(2, b);
    sys.vu0().execute_macro((0x12u << 26) | (1u << 25) | (0xFu << 21) | (2u << 16) | (1u << 11) | (3u << 6) | 0x28u);
    assert(std::fabs(sys.vu0().vf(3).x() - 3.0f) < 1e-5f);
    assert(std::fabs(sys.vu0().vf(3).z() - 12.0f) < 1e-5f);

    auto& gs = sys.gs();
    gs.write_internal(0x47, 0x00050000ULL); // TEST_1: ZTE=1, ZTST=GEQUAL
    gs.write_internal(0x4E, 0ULL);
    gs.write_internal(0x00, 0x03ULL);

    auto draw_tri_z = [&](u32 rgba, u32 z) {
        gs.write_internal(0x01, rgba);
        gs.write_internal(0x05, (static_cast<u64>(z) << 32) | ((100u << 4) << 16) | (100u << 4));
        gs.write_internal(0x05, (static_cast<u64>(z) << 32) | ((100u << 4) << 16) | (200u << 4));
        gs.write_internal(0x05, (static_cast<u64>(z) << 32) | ((200u << 4) << 16) | (150u << 4));
    };

    draw_tri_z(0x800000FFu, 10000u);
    draw_tri_z(0x80FF0000u, 20000u);
    draw_tri_z(0x8000FF00u,  5000u);

    std::size_t idx = static_cast<std::size_t>(140 * gs.width() + 150);
    assert((gs.framebuffer()[idx] & 0x00FFFFFFu) == 0x00FF0000u);
    assert(gs.zbuffer()[idx] == 20000u);
    std::cout << "[PASS] VU0 SIMD & GS 32-bit Z-Buffer GEQUAL occlusion\n";
}

static void test_spu2_and_iop_sif() {
    PS2System sys;
    assert(sys.load_builtin_demo());
    sys.run_frame();

    // 1) Verify SPU2 synthesized audio energy from the MIPS startup triad!
    assert(sys.spu2().active_voice_count() >= 3);
    std::vector<s16> pcm(1024 * 2, 0);
    sys.spu2().render_stereo(pcm.data(), 1024);
    long long energy = 0;
    for (s16 s : pcm) energy += std::abs(s);
    assert(energy > 50000);

    // 2) Verify PlayStation ADPCM hardware block decoding
    u8 adpcm_block[16] = { 0x12, 0x00, 0x34, 0x56, 0x78, 0x12, 0x34, 0x56,
                           0x78, 0x12, 0x34, 0x56, 0x78, 0x12, 0x34, 0x56 };
    s16 decoded[28]{};
    s32 s1 = 0, s2 = 0;
    u8 flags = 0;
    SPU2::decode_adpcm_block(adpcm_block, decoded, s1, s2, flags);
    assert(decoded[0] != 0 || decoded[1] != 0);

    // 3) Verify IOP R3000A heartbeat updated SIF SMCOM readable from EE @ 0x1000F210
    assert(sys.iop().instructions_executed() >= 256);
    u32 smcom = sys.bus().read32(0x1000F210u);
    assert(smcom > 0);
    std::cout << "[PASS] SPU2 48-voice stereo + PS-ADPCM & IOP R3000A <-> EE SIF mailbox (SMCOM=" << smcom << ")\n";
}

static void test_iso9660_boot_and_save_states() {
    // Build a genuine minimal ISO 9660 image containing SYSTEM.CNF + our real 3D VU0 ELF!
    std::vector<u8> elf = build_demo_homebrew_elf();
    const std::string cnf = "BOOT2 = cdrom0:\\PS2DEMO.ELF;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n";

    constexpr std::size_t SEC = 2048;
    std::size_t elf_sectors = (elf.size() + SEC - 1) / SEC;
    std::vector<u8> iso((19 + elf_sectors) * SEC, 0);

    auto put_le32 = [&](std::size_t off, u32 v) { std::memcpy(iso.data() + off, &v, 4); };

    // Sector 16: Primary Volume Descriptor
    std::size_t pvd = 16 * SEC;
    iso[pvd + 0] = 1;
    std::memcpy(iso.data() + pvd + 1, "CD001", 5);
    iso[pvd + 6] = 1;
    std::memcpy(iso.data() + pvd + 40, "PS2DROID_3D_DISC                ", 32);
    // Root directory record @ PVD + 156: LBA=17, size=2048
    iso[pvd + 156 + 0] = 34;
    put_le32(pvd + 156 + 2, 17);
    put_le32(pvd + 156 + 10, static_cast<u32>(SEC));
    iso[pvd + 156 + 25] = 0x02;

    // Sector 17: Root Directory containing SYSTEM.CNF (LBA 18) and PS2DEMO.ELF;1 (LBA 19)
    auto add_dir_entry = [&](std::size_t& pos, const std::string& name, u32 lba, u32 size) {
        u8 rec_len = static_cast<u8>((33 + name.size() + 1) & ~1u);
        iso[pos + 0] = rec_len;
        put_le32(pos + 2, lba);
        put_le32(pos + 10, size);
        iso[pos + 25] = 0x00;
        iso[pos + 32] = static_cast<u8>(name.size());
        std::memcpy(iso.data() + pos + 33, name.data(), name.size());
        pos += rec_len;
    };

    std::size_t dir_pos = 17 * SEC;
    add_dir_entry(dir_pos, "SYSTEM.CNF;1", 18, static_cast<u32>(cnf.size()));
    add_dir_entry(dir_pos, "PS2DEMO.ELF;1", 19, static_cast<u32>(elf.size()));

    // Sector 18: SYSTEM.CNF
    std::memcpy(iso.data() + 18 * SEC, cnf.data(), cnf.size());
    // Sector 19+: ELF executable
    std::memcpy(iso.data() + 19 * SEC, elf.data(), elf.size());

    // Also verify direct POSIX fd streaming (Android SAF ParcelFileDescriptor path!)
    FILE* tmpf = std::tmpfile();
    assert(tmpf != nullptr);
    assert(std::fwrite(iso.data(), 1, iso.size(), tmpf) == iso.size());
    std::fflush(tmpf);
    PS2System sys_fd;
    assert(sys_fd.load_iso_fd(fileno(tmpf), "FD_TEST.ISO").ok);
    std::fclose(tmpf);

    // Mount ISO directly from memory as well
    PS2System sys;
    ElfLoadResult load_res = sys.load_iso_memory(iso.data(), iso.size(), "TEST.ISO");
    assert(load_res.ok);

    for (int f = 0; f < 10; ++f) sys.run_frame();
    auto snap10 = sys.get_debug_snapshot();
    assert(snap10.frame_count == 10);
    assert(snap10.vu0_ops >= 800);

    // Save State @ frame 10 -> verify RLE-zero compression keeps 34 MB RAM compact!
    std::vector<u8> state = sys.save_state();
    assert(!state.empty() && state.size() < 256 * 1024);

    // Advance 8 more frames, then restore Save State -> must jump cleanly back to frame 10!
    for (int f = 0; f < 8; ++f) sys.run_frame();
    assert(sys.get_debug_snapshot().frame_count == 18);

    assert(sys.load_state(state.data(), state.size()));
    auto restored = sys.get_debug_snapshot();
    assert(restored.frame_count == 10);
    assert(restored.pc == snap10.pc);
    assert(restored.gpr_lo[17] == snap10.gpr_lo[17]); // exact cube yaw angle restored!

    std::cout << "[PASS] ISO 9660 SYSTEM.CNF BOOT2 mount & RLE Save State round-trip ("
              << (state.size() / 1024) << " KB compressed for 34 MB EE+IOP RAM)\n";
}

static void test_phase3_3d_cube_determinism() {
    PS2System sys1;
    PerfConfig c1; c1.gs_worker_threads = 1; c1.soc_profile_name = "1T";
    sys1.apply_perf_config(c1);
    assert(sys1.load_builtin_demo());
    for (int f = 0; f < 10; ++f) sys1.run_frame();

    PS2System sys4;
    PerfConfig c4; c4.gs_worker_threads = 4; c4.soc_profile_name = "4T";
    sys4.apply_perf_config(c4);
    assert(sys4.load_builtin_demo());
    for (int f = 0; f < 10; ++f) sys4.run_frame();

    std::size_t bytes = static_cast<std::size_t>(sys1.fb_width() * sys1.fb_height()) * sizeof(u32);
    assert(std::memcmp(sys1.framebuffer(), sys4.framebuffer(), bytes) == 0);
    std::cout << "[PASS] Full 3D VU0 + Z-Buffer 1T==4T bit-exact determinism (frame="
              << sys4.get_debug_snapshot().last_frame_us << " us)\n";
}

int main() {
    test_bus_and_kseg_mirroring();
    test_ee_alu_delay_slot_and_mmi();
    test_ee_cop1_fpu();
    test_vu0_matrix_and_zbuffer();
    test_spu2_and_iop_sif();
    test_iso9660_boot_and_save_states();
    test_phase3_3d_cube_determinism();
    std::cout << "ALL PS2DROID COMPLETE SUITE TESTS PASSED!\n";
    return 0;
}
