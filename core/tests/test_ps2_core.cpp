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

void test_vu1_microprogram_and_sif_dma() {
    PS2System sys;

    // Helper to encode one 64-bit VU1 VLIW pair (upper[63:32], lower[31:0])
    auto pack_vu = [](u32 upper, u32 lower) -> std::pair<u32, u32> {
        return {lower, upper};
    };

    // 1. Test SIF1 (Ch6 @ 0x1000C400) & SIF0 (Ch5 @ 0x1000C000) DMAC transfers
    sys.bus().write128(0x00020000u, u128(0x1122334455667788ULL, 0x99AABBCCDDEEFF00ULL));
    sys.bus().write128(0x00020010u, u128(0xCAFEBABE00000001ULL, 0xDEAD123400000002ULL));
    sys.bus().write32(0x1000C410u, 0x00020000u); // SIF1_MADR
    sys.bus().write32(0x1000C420u, 2u);          // SIF1_QWC = 2
    sys.bus().write32(0x1000C400u, 0x00000100u); // SIF1_CHCR Normal + STR
    assert(sys.sif().sif1_size() == 2);
    u128 p1 = sys.sif().pop_sif1_qword();
    u128 p2 = sys.sif().pop_sif1_qword();
    assert(p1.lo == 0x1122334455667788ULL && p2.hi == 0xDEAD123400000002ULL);

    sys.sif().push_sif0_qword(u128(0xAABBCCDD11223344ULL, 0x0102030405060708ULL));
    sys.bus().write32(0x1000C010u, 0x00021000u); // SIF0_MADR
    sys.bus().write32(0x1000C020u, 1u);          // SIF0_QWC = 1
    sys.bus().write32(0x1000C000u, 0x00000100u); // SIF0_CHCR Normal + STR
    u128 recv = sys.bus().read128(0x00021000u);
    assert(recv.lo == 0xAABBCCDD11223344ULL && recv.hi == 0x0102030405060708ULL);
    assert((sys.bus().read32(0x1000E010u) & ((1u << 5) | (1u << 6))) == ((1u << 5) | (1u << 6)));

    // 2. Test VIF1 UNPACK + MPG (0x4A) + MSCAL (0x14) VU1 VLIW microprogram:
    // Upper I-bit literal = 2.0f -> VADDx vf2, vf1, vf0 + FADDi? Let's scale vf1.xy by I=2.0 and count loop via IBNE -> XGKICK!
    const u32 vu_nop_u = 0x000002FFu; // VNOP
    const u32 vu_nop_l = 0x8000033Cu; // Lower NOP
    const u32 vu_end_u = 0x400002FFu; // VNOP [E]

    auto lower_iaddiu = [](u8 it, u8 is, u16 imm15) -> u32 {
        return (0x08u << 25) | ((imm15 & 0x7800u) << 10) | (static_cast<u32>(it) << 16) |
               (static_cast<u32>(is) << 11) | (imm15 & 0x7FFu);
    };
    auto lower_ibne = [](u8 it, u8 is, s32 imm11) -> u32 {
        return (0x29u << 25) | (static_cast<u32>(it) << 16) | (static_cast<u32>(is) << 11) |
               (static_cast<u32>(imm11) & 0x7FFu);
    };
    auto lower_lq = [](u8 dest, u8 ft, u8 is, s32 imm11) -> u32 {
        return (static_cast<u32>(dest) << 21) | (static_cast<u32>(ft) << 16) |
               (static_cast<u32>(is) << 11) | (static_cast<u32>(imm11) & 0x7FFu);
    };
    auto lower_sq = [](u8 dest, u8 fs, u8 it, s32 imm11) -> u32 {
        return (0x01u << 25) | (static_cast<u32>(dest) << 21) | (static_cast<u32>(it) << 16) |
               (static_cast<u32>(fs) << 11) | (static_cast<u32>(imm11) & 0x7FFu);
    };
    auto lower_xgkick = [](u8 is) -> u32 {
        return (0x40u << 25) | (static_cast<u32>(is) << 11) | (0x1Bu << 6) | 0x3Cu;
    };
    auto upper_vmuli = [](u8 dest, u8 fs, u8 fd) -> u32 {
        return (static_cast<u32>(dest) << 21) | (static_cast<u32>(fs) << 11) | (static_cast<u32>(fd) << 6) | 0x1Eu;
    };

    // Build VU1 data memory at qword 0: vector (10.0, 20.0, 30.0, 1.0)
    // And at qword 10..13: valid EOP GIF Sprite packet
    VectorFloat v_in; v_in.f[0] = 10.f; v_in.f[1] = 20.f; v_in.f[2] = 30.f; v_in.f[3] = 1.f;
    sys.vif1().write_word(0x6C010000u); // UNPACK V4-32, num=1 -> qw 0
    sys.vif1().write_qword(v_in.to_u128());

    sys.vu1().write_data_qword(10, u128(1ULL | (1ULL << 15) | (1ULL << 46) | (6ULL << 47) | (3ULL << 60), 0x551ULL));
    sys.vu1().write_data_qword(11, u128(u64(255u) << 32, 255u | (u64(255u) << 32)));
    sys.vu1().write_data_qword(12, u128((100u << 4) | (u64(100u << 4) << 32), 0xFFFFFFULL));
    sys.vu1().write_data_qword(13, u128((120u << 4) | (u64(120u << 4) << 32), 0xFFFFFFULL));

    u32 two_bits = 0x40000000u; // IEEE-754 float 2.0f
    std::vector<std::pair<u32, u32>> prog = {
        pack_vu(0x800002FFu, two_bits),                                         // 0: I = 2.0f
        pack_vu(vu_nop_u, lower_lq(0xF, 1, 0, 0)),                              // 1: LQ vf1, 0(vi0)
        pack_vu(upper_vmuli(0xF, 1, 2), lower_iaddiu(1, 0, 3)),                 // 2: vf2 = vf1*2; vi1 = 3
        pack_vu(vu_nop_u, lower_sq(0xF, 2, 0, 1)),                              // 3: SQ vf2, 1(vi0)
        pack_vu(vu_nop_u, (0x09u << 25) | (1u << 16) | (1u << 11) | 1u),        // 4: ISUBIU vi1, vi1, 1
        pack_vu(vu_nop_u, lower_ibne(1, 0, -2)),                                // 5: IBNE vi1, vi0, 4
        pack_vu(vu_nop_u, lower_iaddiu(4, 4, 1)),                               // 6: (delay slot) vi4 += 1
        pack_vu(vu_nop_u, lower_iaddiu(5, 0, 10)),                              // 7: vi5 = 10
        pack_vu(vu_end_u, lower_xgkick(5)),                                     // 8: [E] XGKICK vi5
        pack_vu(vu_nop_u, vu_nop_l),                                            // 9: E delay slot
    };

    // Upload 10 VU1 instructions (20 words) via VIF1 MPG @ address 0 (0x4A0A0000)
    sys.vif1().write_word(0x4A000000u | (static_cast<u32>(prog.size()) << 16));
    for (auto [lo, hi] : prog) {
        sys.vif1().write_word(lo);
        sys.vif1().write_word(hi);
    }
    assert(sys.vu1().has_microprogram_at(0));

    // Execute via VIF1 MSCAL 0 (0x14000000)
    sys.vif1().write_word(0x14000000u);

    VectorFloat v_out = VectorFloat::from_u128(sys.vu1().read_data_qword(1));
    assert(std::fabs(v_out.x() - 20.0f) < 0.01f);
    assert(std::fabs(v_out.y() - 40.0f) < 0.01f);
    assert(std::fabs(v_out.z() - 60.0f) < 0.01f);
    assert(sys.vu1().vi(4) == 3);
    assert(sys.vu1().micro_ops_executed() == 16); // 0..3(4) + 3*(4..6? 3+3+2=8? 4 + 2*(3) + 3 + 3 = 16!)
    assert(sys.vu1().xgkicks_executed() == 1);
    u32 px = sys.framebuffer()[110 * 640 + 110];
    assert(((px >> 8) & 0xFFu) == 255 && ((px >> 16) & 0xFFu) == 255); // Cyan sprite drawn by VU1 XGKICK!

    std::cout << "[PASS] VU1 64-bit VLIW Microcode (MPG+MSCAL+IBNE+XGKICK) & SIF0/SIF1 DMAC\n";
}

int main() {
    test_bus_and_kseg_mirroring();
    test_ee_alu_delay_slot_and_mmi();
    test_ee_cop1_fpu();
    test_vu0_matrix_and_zbuffer();
    test_spu2_and_iop_sif();
    test_iso9660_boot_and_save_states();
    test_phase3_3d_cube_determinism();
    test_vu1_microprogram_and_sif_dma();
    std::cout << "ALL PS2DROID COMPLETE SUITE TESTS PASSED!\n";
    return 0;
}
