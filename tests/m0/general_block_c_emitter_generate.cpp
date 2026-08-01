#include "c_emitter.hpp"
#include "rooted_block_planner.hpp"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace precomp = psprecomp::recompiler;
namespace pdiscovery = psprecomp::recompiler::discovery;

namespace {

constexpr std::uint32_t kBasePc = UINT32_C(0x00001000);

std::vector<std::uint32_t> mixed_block() {
  return {
      UINT32_C(0x3c080000),  // lui t0,0
      UINT32_C(0x25082000),  // addiu t0,t0,0x2000
      UINT32_C(0x24091234),  // addiu t1,zero,0x1234
      UINT32_C(0xad090000),  // sw t1,0(t0)
      UINT32_C(0x8d0a0000),  // lw t2,0(t0)
      UINT32_C(0x012a5821),  // addu t3,t1,t2
      UINT32_C(0x112a0002),  // beq t1,t2,2
      UINT32_C(0x240c0007),  // addiu t4,zero,7
  };
}

precomp::CBlockIdentity identity() {
  return {
      "general_main_mixed_compiled",
      "synthetic/general-main-mixed",
      ".text",
      "ordinary-entry",
      "sha256:relocated-image-v1:synthetic-general-main-mixed",
      "general-block-c-emitter-generate",
      1U,
  };
}

precomp::CBlockIdentity likely_identity(const std::string& stem) {
  return {
      stem,
      "synthetic/general-main-likely",
      ".text",
      stem,
      "sha256:relocated-image-v1:synthetic-general-main-likely",
      "general-block-c-emitter-generate",
      1U,
  };
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: general_block_c_emitter_generate <output.c>\n";
    return 2;
  }
  const precomp::CMainBlockRequest request{
      mixed_block(), kBasePc, identity(), false, 0U};
  const auto result = precomp::emit_main_block_c(request);
  if (!result.succeeded()) {
    std::cerr << result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest beql_request{
      {UINT32_C(0x50220002), UINT32_C(0x24030009)},
      UINT32_C(0x00003000),
      likely_identity("general_main_beql_compiled"),
      false,
      0U};
  const auto beql_result = precomp::emit_main_block_c(beql_request);
  if (!beql_result.succeeded()) {
    std::cerr << beql_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest bnel_request{
      {UINT32_C(0x5422fffe), UINT32_C(0x24030009)},
      UINT32_C(0x00003100),
      likely_identity("general_main_bnel_compiled"),
      false,
      0U};
  const auto bnel_result = precomp::emit_main_block_c(bnel_request);
  if (!bnel_result.succeeded()) {
    std::cerr << bnel_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest lui_delay_request{
      {UINT32_C(0x10400003), UINT32_C(0x3c070004)},
      UINT32_C(0x08804120),
      likely_identity("general_main_lui_delay_compiled"),
      false,
      0U};
  const auto lui_delay_result =
      precomp::emit_main_block_c(lui_delay_request);
  if (!lui_delay_result.succeeded()) {
    std::cerr << lui_delay_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest sll_request{
      {UINT32_C(0x00023a80)},
      UINT32_C(0x00003200),
      likely_identity("general_main_sll_compiled"),
      false,
      0U};
  const auto sll_result = precomp::emit_main_block_c(sll_request);
  if (!sll_result.succeeded()) {
    std::cerr << sll_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest sltu_request{
      {UINT32_C(0x0214102b)},
      UINT32_C(0x00003300),
      likely_identity("general_main_sltu_compiled"),
      false,
      0U};
  const auto sltu_result = precomp::emit_main_block_c(sltu_request);
  if (!sltu_result.succeeded()) {
    std::cerr << sltu_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest sw_delay_request{
      {UINT32_C(0x0c000d40), UINT32_C(0xafbf0004)},
      UINT32_C(0x00003400),
      likely_identity("general_main_sw_delay_compiled"),
      false,
      0U};
  const auto sw_delay_result =
      precomp::emit_main_block_c(sw_delay_request);
  if (!sw_delay_result.succeeded()) {
    std::cerr << sw_delay_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest lbu_request{
      {UINT32_C(0x90830000)},
      UINT32_C(0x00003600),
      likely_identity("general_main_lbu_compiled"),
      false,
      0U};
  const auto lbu_result = precomp::emit_main_block_c(lbu_request);
  if (!lbu_result.succeeded()) {
    std::cerr << lbu_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest subu_request{
      {UINT32_C(0x00821023)},
      UINT32_C(0x00003700),
      likely_identity("general_main_subu_compiled"),
      false,
      0U};
  const auto subu_result = precomp::emit_main_block_c(subu_request);
  if (!subu_result.succeeded()) {
    std::cerr << subu_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest lw_delay_request{
      {UINT32_C(0x0c000e40), UINT32_C(0x8fbf0004)},
      UINT32_C(0x00003800),
      likely_identity("general_main_lw_delay_compiled"),
      false,
      0U};
  const auto lw_delay_result =
      precomp::emit_main_block_c(lw_delay_request);
  if (!lw_delay_result.succeeded()) {
    std::cerr << lw_delay_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest slti_request{
      {UINT32_C(0x28620020)},
      UINT32_C(0x00003900),
      likely_identity("general_main_slti_compiled"),
      false,
      0U};
  const auto slti_result = precomp::emit_main_block_c(slti_request);
  if (!slti_result.succeeded()) {
    std::cerr << slti_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest sltiu_request{
      {UINT32_C(0x2c62ffff)},
      UINT32_C(0x00003a00),
      likely_identity("general_main_sltiu_compiled"),
      false,
      0U};
  const auto sltiu_result = precomp::emit_main_block_c(sltiu_request);
  if (!sltiu_result.succeeded()) {
    std::cerr << sltiu_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest andi_request{
      {UINT32_C(0x30628001)},
      UINT32_C(0x00003b00),
      likely_identity("general_main_andi_compiled"),
      false,
      0U};
  const auto andi_result = precomp::emit_main_block_c(andi_request);
  if (!andi_result.succeeded()) {
    std::cerr << andi_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest sb_delay_request{
      {UINT32_C(0x0c000f40), UINT32_C(0xa3a40400)},
      UINT32_C(0x00003c00),
      likely_identity("general_main_sb_delay_compiled"),
      false,
      0U};
  const auto sb_delay_result =
      precomp::emit_main_block_c(sb_delay_request);
  if (!sb_delay_result.succeeded()) {
    std::cerr << sb_delay_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest sllv_request{
      {UINT32_C(0x00c23804)},
      UINT32_C(0x00003d00),
      likely_identity("general_main_sllv_compiled"),
      false,
      0U};
  const auto sllv_result = precomp::emit_main_block_c(sllv_request);
  if (!sllv_result.succeeded()) {
    std::cerr << sllv_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest bltz_request{
      {UINT32_C(0x06200002), UINT32_C(0x00000000)},
      UINT32_C(0x00003e00),
      likely_identity("general_main_bltz_compiled"),
      false,
      0U};
  const auto bltz_result = precomp::emit_main_block_c(bltz_request);
  if (!bltz_result.succeeded()) {
    std::cerr << bltz_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest or_request{
      {UINT32_C(0x00a72825)},
      UINT32_C(0x00003f00),
      likely_identity("general_main_or_compiled"),
      false,
      0U};
  const auto or_result = precomp::emit_main_block_c(or_request);
  if (!or_result.succeeded()) {
    std::cerr << or_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest likely_lw_request{
      {UINT32_C(0x50220002), UINT32_C(0x8c830000)},
      UINT32_C(0x00004000),
      likely_identity("general_main_likely_lw_compiled"),
      false,
      0U};
  const auto likely_lw_result =
      precomp::emit_main_block_c(likely_lw_request);
  if (!likely_lw_result.succeeded()) {
    std::cerr << likely_lw_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest ext_request{
      {UINT32_C(0x7c622100)},
      UINT32_C(0x00004100),
      likely_identity("general_main_ext_compiled"),
      false,
      0U};
  const auto ext_result = precomp::emit_main_block_c(ext_request);
  if (!ext_result.succeeded()) {
    std::cerr << ext_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest seb_request{
      {UINT32_C(0x7c052420)},
      UINT32_C(0x00004200),
      likely_identity("general_main_seb_compiled"),
      false,
      0U};
  const auto seb_result = precomp::emit_main_block_c(seb_request);
  if (!seb_result.succeeded()) {
    std::cerr << seb_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest nor_request{
      {UINT32_C(0x00071027)},
      UINT32_C(0x00004300),
      likely_identity("general_main_nor_compiled"),
      false,
      0U};
  const auto nor_result = precomp::emit_main_block_c(nor_request);
  if (!nor_result.succeeded()) {
    std::cerr << nor_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest srl_request{
      {UINT32_C(0x000610c2)},
      UINT32_C(0x00004400),
      likely_identity("general_main_srl_compiled"),
      false,
      0U};
  const auto srl_result = precomp::emit_main_block_c(srl_request);
  if (!srl_result.succeeded()) {
    std::cerr << srl_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest lh_request{
      {UINT32_C(0x8482000c)},
      UINT32_C(0x00004500),
      likely_identity("general_main_lh_compiled"),
      false,
      0U};
  const auto lh_result = precomp::emit_main_block_c(lh_request);
  if (!lh_result.succeeded()) {
    std::cerr << lh_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest lb_request{
      {UINT32_C(0x80850000)},
      UINT32_C(0x00004b00),
      likely_identity("general_main_lb_compiled"),
      false,
      0U};
  const auto lb_result = precomp::emit_main_block_c(lb_request);
  if (!lb_result.succeeded()) {
    std::cerr << lb_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest bgez_request{
      {UINT32_C(0x04610002), UINT32_C(0x00000000)},
      UINT32_C(0x00004600),
      likely_identity("general_main_bgez_compiled"),
      false,
      0U};
  const auto bgez_result = precomp::emit_main_block_c(bgez_request);
  if (!bgez_result.succeeded()) {
    std::cerr << bgez_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest bgtz_request{
      {UINT32_C(0x1c600002), UINT32_C(0x00000000)},
      UINT32_C(0x00004700),
      likely_identity("general_main_bgtz_compiled"),
      false,
      0U};
  const auto bgtz_result = precomp::emit_main_block_c(bgtz_request);
  if (!bgtz_result.succeeded()) {
    std::cerr << bgtz_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest blez_request{
      {UINT32_C(0x18600002), UINT32_C(0x00000000)},
      UINT32_C(0x00004c00),
      likely_identity("general_main_blez_compiled"),
      false,
      0U};
  const auto blez_result = precomp::emit_main_block_c(blez_request);
  if (!blez_result.succeeded()) {
    std::cerr << blez_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest ori_request{
      {UINT32_C(0x3449feff)},
      UINT32_C(0x00004d00),
      likely_identity("general_main_ori_compiled"),
      false,
      0U};
  const auto ori_result = precomp::emit_main_block_c(ori_request);
  if (!ori_result.succeeded()) {
    std::cerr << ori_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest and_request{
      {UINT32_C(0x00621824)},
      UINT32_C(0x00004e00),
      likely_identity("general_main_and_compiled"),
      false,
      0U};
  const auto and_result = precomp::emit_main_block_c(and_request);
  if (!and_result.succeeded()) {
    std::cerr << and_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest lbu_delay_request{
      {UINT32_C(0x0c001400), UINT32_C(0x90a20000)},
      UINT32_C(0x00004f00),
      likely_identity("general_main_lbu_delay_compiled"),
      false,
      0U};
  const auto lbu_delay_result =
      precomp::emit_main_block_c(lbu_delay_request);
  if (!lbu_delay_result.succeeded()) {
    std::cerr << lbu_delay_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest xor_request{
      {UINT32_C(0x01451026)},
      UINT32_C(0x00005100),
      likely_identity("general_main_xor_compiled"),
      false,
      0U};
  const auto xor_result = precomp::emit_main_block_c(xor_request);
  if (!xor_result.succeeded()) {
    std::cerr << xor_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest lhu_delay_request{
      {UINT32_C(0x0c0014c0), UINT32_C(0x9602000c)},
      UINT32_C(0x00005200),
      likely_identity("general_main_lhu_delay_compiled"),
      false,
      0U};
  const auto lhu_delay_result =
      precomp::emit_main_block_c(lhu_delay_request);
  if (!lhu_delay_result.succeeded()) {
    std::cerr << lhu_delay_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest movz_request{
      {UINT32_C(0x0044800a)},
      UINT32_C(0x00005400),
      likely_identity("general_main_movz_compiled"),
      false,
      0U};
  const auto movz_result = precomp::emit_main_block_c(movz_request);
  if (!movz_result.succeeded()) {
    std::cerr << movz_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest movn_request{
      {UINT32_C(0x0044800b)},
      UINT32_C(0x00005500),
      likely_identity("general_main_movn_compiled"),
      false,
      0U};
  const auto movn_result = precomp::emit_main_block_c(movn_request);
  if (!movn_result.succeeded()) {
    std::cerr << movn_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest slt_request{
      {UINT32_C(0x0043102a)},
      UINT32_C(0x00005600),
      likely_identity("general_main_slt_compiled"),
      false,
      0U};
  const auto slt_result = precomp::emit_main_block_c(slt_request);
  if (!slt_result.succeeded()) {
    std::cerr << slt_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest sh_request{
      {UINT32_C(0xa5050000)},
      UINT32_C(0x00005700),
      likely_identity("general_main_sh_compiled"),
      false,
      0U};
  const auto sh_result = precomp::emit_main_block_c(sh_request);
  if (!sh_result.succeeded()) {
    std::cerr << sh_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest max_request{
      {UINT32_C(0x0043102c)},
      UINT32_C(0x00005800),
      likely_identity("general_main_max_compiled"),
      false,
      0U};
  const auto max_result = precomp::emit_main_block_c(max_request);
  if (!max_result.succeeded()) {
    std::cerr << max_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest min_request{
      {UINT32_C(0x0043102d)},
      UINT32_C(0x00005900),
      likely_identity("general_main_min_compiled"),
      false,
      0U};
  const auto min_result = precomp::emit_main_block_c(min_request);
  if (!min_result.succeeded()) {
    std::cerr << min_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest bgtzl_request{
      {UINT32_C(0x5c400002), UINT32_C(0x00000000)},
      UINT32_C(0x00005a00),
      likely_identity("general_main_bgtzl_compiled"),
      false,
      0U};
  const auto bgtzl_result = precomp::emit_main_block_c(bgtzl_request);
  if (!bgtzl_result.succeeded()) {
    std::cerr << bgtzl_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest blezl_request{
      {UINT32_C(0x58400002), UINT32_C(0x00000000)},
      UINT32_C(0x00005b00),
      likely_identity("general_main_blezl_compiled"),
      false,
      0U};
  const auto blezl_result = precomp::emit_main_block_c(blezl_request);
  if (!blezl_result.succeeded()) {
    std::cerr << blezl_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest sra_request{
      {UINT32_C(0x00021083)},
      UINT32_C(0x00005c00),
      likely_identity("general_main_sra_compiled"),
      false,
      0U};
  const auto sra_result = precomp::emit_main_block_c(sra_request);
  if (!sra_result.succeeded()) {
    std::cerr << sra_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest lwl_request{
      {UINT32_C(0x88820003)},
      UINT32_C(0x00003500),
      likely_identity("general_main_lwl_compiled"),
      false,
      0U};
  const auto lwl_result = precomp::emit_main_block_c(lwl_request);
  if (!lwl_result.succeeded()) {
    std::cerr << lwl_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest lwr_request{
      {UINT32_C(0x98820003)},
      UINT32_C(0x00005d00),
      likely_identity("general_main_lwr_compiled"),
      false,
      0U};
  const auto lwr_result = precomp::emit_main_block_c(lwr_request);
  if (!lwr_result.succeeded()) {
    std::cerr << lwr_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest swl_request{
      {UINT32_C(0xa8890003)},  // swl t1,3(a0)
      UINT32_C(0x00005e00),
      likely_identity("general_main_swl_compiled"),
      false,
      0U};
  const auto swl_result = precomp::emit_main_block_c(swl_request);
  if (!swl_result.succeeded()) {
    std::cerr << swl_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest swr_request{
      {UINT32_C(0xb8890003)},  // swr t1,3(a0)
      UINT32_C(0x00005f00),
      likely_identity("general_main_swr_compiled"),
      false,
      0U};
  const auto swr_result = precomp::emit_main_block_c(swr_request);
  if (!swr_result.succeeded()) {
    std::cerr << swr_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest lwc1_request{
      {UINT32_C(0xc4820004)},  // lwc1 $f2,4(a0)
      UINT32_C(0x00006000),
      likely_identity("general_main_lwc1_compiled"),
      false,
      0U};
  const auto lwc1_result = precomp::emit_main_block_c(lwc1_request);
  if (!lwc1_result.succeeded()) {
    std::cerr << lwc1_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest swc1_request{
      {UINT32_C(0xe4830004)},  // swc1 $f3,4(a0)
      UINT32_C(0x00006100),
      likely_identity("general_main_swc1_compiled"),
      false,
      0U};
  const auto swc1_result = precomp::emit_main_block_c(swc1_request);
  if (!swc1_result.succeeded()) {
    std::cerr << swc1_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest mfc1_request{
      {UINT32_C(0x44021800)},  // mfc1 v0,$f3
      UINT32_C(0x00006200),
      likely_identity("general_main_mfc1_compiled"),
      false,
      0U};
  const auto mfc1_result = precomp::emit_main_block_c(mfc1_request);
  if (!mfc1_result.succeeded()) {
    std::cerr << mfc1_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest mtc1_request{
      {UINT32_C(0x44822800)},  // mtc1 v0,$f5
      UINT32_C(0x00006300),
      likely_identity("general_main_mtc1_compiled"),
      false,
      0U};
  const auto mtc1_result = precomp::emit_main_block_c(mtc1_request);
  if (!mtc1_result.succeeded()) {
    std::cerr << mtc1_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest movs_request{
      {UINT32_C(0x46001906)},  // mov.s $f4,$f3
      UINT32_C(0x00006400),
      likely_identity("general_main_movs_compiled"),
      false,
      0U};
  const auto movs_result = precomp::emit_main_block_c(movs_request);
  if (!movs_result.succeeded()) {
    std::cerr << movs_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest cfc1_request{
      {UINT32_C(0x4442f800)},  // cfc1 v0,$31
      UINT32_C(0x00006500),
      likely_identity("general_main_cfc1_compiled"),
      false,
      0U};
  const auto cfc1_result = precomp::emit_main_block_c(cfc1_request);
  if (!cfc1_result.succeeded()) {
    std::cerr << cfc1_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest sync_request{
      // addiu v0,zero,7 then sync: a linear body followed by the barrier
      // terminal, so the generated block proves the body retires and the
      // barrier operation closes the block.
      {UINT32_C(0x24020007), UINT32_C(0x0000000f)},
      UINT32_C(0x00006600),
      likely_identity("general_main_sync_compiled"),
      false,
      0U};
  const auto sync_result = precomp::emit_main_block_c(sync_request);
  if (!sync_result.succeeded()) {
    std::cerr << sync_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest rotr_request{
      {UINT32_C(0x00231fc2)},  // rotr v1,v1,31
      UINT32_C(0x00006700),
      likely_identity("general_main_rotr_compiled"),
      false,
      0U};
  const auto rotr_result = precomp::emit_main_block_c(rotr_request);
  if (!rotr_result.succeeded()) {
    std::cerr << rotr_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest wsbw_request{
      {UINT32_C(0x7c0358e0)},  // wsbw t3,v1
      UINT32_C(0x00006800),
      likely_identity("general_main_wsbw_compiled"),
      false,
      0U};
  const auto wsbw_result = precomp::emit_main_block_c(wsbw_request);
  if (!wsbw_result.succeeded()) {
    std::cerr << wsbw_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest cop0_request{
      {UINT32_C(0x40026000)},  // mfc0 v0,Status
      UINT32_C(0x00006900),
      likely_identity("general_main_cop0_read_compiled"),
      false,
      0U};
  const auto cop0_result = precomp::emit_main_block_c(cop0_request);
  if (!cop0_result.succeeded()) {
    std::cerr << cop0_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest ins_request{
      // ins: rs=t0(8), rt=t1(9), msb=11, lsb=4 (narrow field, non-zero lsb)
      {UINT32_C(0x7d095904)},
      UINT32_C(0x00006400),
      likely_identity("general_main_ins_compiled"),
      false,
      0U};
  const auto ins_result = precomp::emit_main_block_c(ins_request);
  if (!ins_result.succeeded()) {
    std::cerr << ins_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest ins_full_request{
      // ins: rs=t2(10), rt=t3(11), msb=31, lsb=0 (full-width field)
      {UINT32_C(0x7d4bf804)},
      UINT32_C(0x00006500),
      likely_identity("general_main_ins_full_compiled"),
      false,
      0U};
  const auto ins_full_result = precomp::emit_main_block_c(ins_full_request);
  if (!ins_full_result.succeeded()) {
    std::cerr << ins_full_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest ins_single_bit_request{
      // ins: rs=t4(12), rt=t5(13), msb=20, lsb=20 (single-bit field)
      {UINT32_C(0x7d8da504)},
      UINT32_C(0x00006600),
      likely_identity("general_main_ins_single_bit_compiled"),
      false,
      0U};
  const auto ins_single_bit_result =
      precomp::emit_main_block_c(ins_single_bit_request);
  if (!ins_single_bit_result.succeeded()) {
    std::cerr << ins_single_bit_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest ins_same_reg_request{
      // ins: rs=t6(14), rt=t6(14), msb=15, lsb=8 (rs == rt)
      {UINT32_C(0x7dce7a04)},
      UINT32_C(0x00006700),
      likely_identity("general_main_ins_same_reg_compiled"),
      false,
      0U};
  const auto ins_same_reg_result =
      precomp::emit_main_block_c(ins_same_reg_request);
  if (!ins_same_reg_result.succeeded()) {
    std::cerr << ins_same_reg_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest ins_mask_discard_request{
      // ins: rs=t7(15), rt=s0(16), msb=3, lsb=0 (source bits above field
      // width must be discarded by the mask)
      {UINT32_C(0x7df01804)},
      UINT32_C(0x00006800),
      likely_identity("general_main_ins_mask_discard_compiled"),
      false,
      0U};
  const auto ins_mask_discard_result =
      precomp::emit_main_block_c(ins_mask_discard_request);
  if (!ins_mask_discard_result.succeeded()) {
    std::cerr << ins_mask_discard_result.diagnostic.message << '\n';
    return 1;
  }
  const precomp::CMainBlockRequest shared_request{
      {UINT32_C(0x24080001), UINT32_C(0x24090002),
       UINT32_C(0x11090002), UINT32_C(0x240a0003)},
      UINT32_C(0x00004800),
      likely_identity("general_main_shared_body"),
      false,
      0U};
  const precomp::CMainBlockRequest shared_target_request{
      {UINT32_C(0x00000000)},
      UINT32_C(0x00004810),
      likely_identity("general_main_shared_target_body"),
      false,
      0U};
  const precomp::CMainBlockRequest indirect_source_request{
      {UINT32_C(0x03e00008), UINT32_C(0x00000000)},
      UINT32_C(0x00004900),
      likely_identity("general_main_indirect_source_body"),
      false,
      0U};
  const precomp::CMainBlockRequest indirect_target_request{
      {UINT32_C(0x00000000)},
      UINT32_C(0x00004a00),
      likely_identity("general_main_indirect_target_body"),
      false,
      0U};
  pdiscovery::RootedCompiledProgramPlan shared_program;
  shared_program.status =
      pdiscovery::RootedCompiledProgramPlanStatus::Success;
  shared_program.artifacts.push_back(
      {0U,
       "general_main_shared_body_artifact",
       shared_request,
       {
           {1U, UINT32_C(0x00004800), 0U,
            "general_main_shared_host"},
           {2U, UINT32_C(0x00004804), 1U,
            "general_main_shared_suffix"},
           {3U, UINT32_C(0x00004808), 2U,
            "general_main_shared_terminal"},
       }});
  shared_program.artifacts.push_back(
      {1U,
       "general_main_shared_target_body_artifact",
       shared_target_request,
       {
           {4U, UINT32_C(0x00004810), 0U,
           "general_main_shared_target_body"},
       }});
  shared_program.artifacts.push_back(
      {2U,
       "general_main_indirect_source_body_artifact",
       indirect_source_request,
       {
           {5U, UINT32_C(0x00004900), 0U,
            "general_main_indirect_source_body"},
       }});
  shared_program.artifacts.push_back(
      {3U,
       "general_main_indirect_target_body_artifact",
       indirect_target_request,
       {
           {6U, UINT32_C(0x00004a00), 0U,
            "general_main_indirect_target_body"},
       }});
  for (std::uint32_t source_id = 1U; source_id <= 3U; ++source_id) {
    pdiscovery::RootedCompiledSuccessorPlan successor;
    successor.source_implementation_id = source_id;
    successor.target_implementation_id = 4U;
    successor.source_node_id = 0U;
    successor.target_owner_node_id = 1U;
    successor.candidate.pc = UINT32_C(0x00004810);
    shared_program.successors.push_back(std::move(successor));
  }
  pdiscovery::RootedCompiledSuccessorPlan indirect_successor;
  indirect_successor.source_implementation_id = 5U;
  indirect_successor.target_implementation_id = 6U;
  indirect_successor.source_node_id = 2U;
  indirect_successor.target_owner_node_id = 3U;
  indirect_successor.candidate.pc = UINT32_C(0x00004a00);
  indirect_successor.kind =
      pdiscovery::RootedCompiledSuccessorKind::IndirectJump;
  indirect_successor.target_register = std::uint8_t{31U};
  shared_program.successors.push_back(std::move(indirect_successor));
  const auto shared_program_result =
      pdiscovery::emit_rooted_compiled_program_c(
          shared_program, "general_main_shared_program");
  if (!shared_program_result.succeeded()) {
    std::cerr << shared_program_result.diagnostic.message << '\n';
    return 1;
  }
  std::ofstream output(argv[1], std::ios::binary | std::ios::trunc);
  if (!output) {
    std::cerr << "could not open generated C output\n";
    return 1;
  }
  output.write(result.source.data(),
               static_cast<std::streamsize>(result.source.size()));
  output.write(beql_result.source.data(),
               static_cast<std::streamsize>(beql_result.source.size()));
  output.write(bnel_result.source.data(),
               static_cast<std::streamsize>(bnel_result.source.size()));
  output.write(
      lui_delay_result.source.data(),
      static_cast<std::streamsize>(lui_delay_result.source.size()));
  output.write(sll_result.source.data(),
               static_cast<std::streamsize>(sll_result.source.size()));
  output.write(sltu_result.source.data(),
               static_cast<std::streamsize>(sltu_result.source.size()));
  output.write(
      sw_delay_result.source.data(),
      static_cast<std::streamsize>(sw_delay_result.source.size()));
  output.write(lbu_result.source.data(),
               static_cast<std::streamsize>(lbu_result.source.size()));
  output.write(subu_result.source.data(),
               static_cast<std::streamsize>(subu_result.source.size()));
  output.write(
      lw_delay_result.source.data(),
      static_cast<std::streamsize>(lw_delay_result.source.size()));
  output.write(slti_result.source.data(),
               static_cast<std::streamsize>(slti_result.source.size()));
  output.write(sltiu_result.source.data(),
               static_cast<std::streamsize>(sltiu_result.source.size()));
  output.write(andi_result.source.data(),
               static_cast<std::streamsize>(andi_result.source.size()));
  output.write(
      sb_delay_result.source.data(),
      static_cast<std::streamsize>(sb_delay_result.source.size()));
  output.write(sllv_result.source.data(),
               static_cast<std::streamsize>(sllv_result.source.size()));
  output.write(bltz_result.source.data(),
               static_cast<std::streamsize>(bltz_result.source.size()));
  output.write(or_result.source.data(),
               static_cast<std::streamsize>(or_result.source.size()));
  output.write(
      likely_lw_result.source.data(),
      static_cast<std::streamsize>(likely_lw_result.source.size()));
  output.write(ext_result.source.data(),
               static_cast<std::streamsize>(ext_result.source.size()));
  output.write(seb_result.source.data(),
               static_cast<std::streamsize>(seb_result.source.size()));
  output.write(nor_result.source.data(),
               static_cast<std::streamsize>(nor_result.source.size()));
  output.write(srl_result.source.data(),
               static_cast<std::streamsize>(srl_result.source.size()));
  output.write(lh_result.source.data(),
               static_cast<std::streamsize>(lh_result.source.size()));
  output.write(lb_result.source.data(),
               static_cast<std::streamsize>(lb_result.source.size()));
  output.write(bgez_result.source.data(),
               static_cast<std::streamsize>(bgez_result.source.size()));
  output.write(bgtz_result.source.data(),
               static_cast<std::streamsize>(bgtz_result.source.size()));
  output.write(blez_result.source.data(),
               static_cast<std::streamsize>(blez_result.source.size()));
  output.write(ori_result.source.data(),
               static_cast<std::streamsize>(ori_result.source.size()));
  output.write(and_result.source.data(),
               static_cast<std::streamsize>(and_result.source.size()));
  output.write(
      lbu_delay_result.source.data(),
      static_cast<std::streamsize>(lbu_delay_result.source.size()));
  output.write(xor_result.source.data(),
               static_cast<std::streamsize>(xor_result.source.size()));
  output.write(
      lhu_delay_result.source.data(),
      static_cast<std::streamsize>(lhu_delay_result.source.size()));
  output.write(movz_result.source.data(),
               static_cast<std::streamsize>(movz_result.source.size()));
  output.write(movn_result.source.data(),
               static_cast<std::streamsize>(movn_result.source.size()));
  output.write(slt_result.source.data(),
               static_cast<std::streamsize>(slt_result.source.size()));
  output.write(sh_result.source.data(),
               static_cast<std::streamsize>(sh_result.source.size()));
  output.write(max_result.source.data(),
               static_cast<std::streamsize>(max_result.source.size()));
  output.write(min_result.source.data(),
               static_cast<std::streamsize>(min_result.source.size()));
  output.write(bgtzl_result.source.data(),
               static_cast<std::streamsize>(bgtzl_result.source.size()));
  output.write(blezl_result.source.data(),
               static_cast<std::streamsize>(blezl_result.source.size()));
  output.write(sra_result.source.data(),
               static_cast<std::streamsize>(sra_result.source.size()));
  output.write(lwl_result.source.data(),
               static_cast<std::streamsize>(lwl_result.source.size()));
  output.write(lwr_result.source.data(),
               static_cast<std::streamsize>(lwr_result.source.size()));
  output.write(swl_result.source.data(),
               static_cast<std::streamsize>(swl_result.source.size()));
  output.write(swr_result.source.data(),
               static_cast<std::streamsize>(swr_result.source.size()));
  output.write(lwc1_result.source.data(),
               static_cast<std::streamsize>(lwc1_result.source.size()));
  output.write(swc1_result.source.data(),
               static_cast<std::streamsize>(swc1_result.source.size()));
  output.write(mfc1_result.source.data(),
               static_cast<std::streamsize>(mfc1_result.source.size()));
  output.write(mtc1_result.source.data(),
               static_cast<std::streamsize>(mtc1_result.source.size()));
  output.write(movs_result.source.data(),
               static_cast<std::streamsize>(movs_result.source.size()));
  output.write(cfc1_result.source.data(),
               static_cast<std::streamsize>(cfc1_result.source.size()));
  output.write(sync_result.source.data(),
               static_cast<std::streamsize>(sync_result.source.size()));
  output.write(rotr_result.source.data(),
               static_cast<std::streamsize>(rotr_result.source.size()));
  output.write(wsbw_result.source.data(),
               static_cast<std::streamsize>(wsbw_result.source.size()));
  output.write(cop0_result.source.data(),
               static_cast<std::streamsize>(cop0_result.source.size()));
  output.write(ins_result.source.data(),
               static_cast<std::streamsize>(ins_result.source.size()));
  output.write(ins_full_result.source.data(),
               static_cast<std::streamsize>(ins_full_result.source.size()));
  output.write(
      ins_single_bit_result.source.data(),
      static_cast<std::streamsize>(ins_single_bit_result.source.size()));
  output.write(
      ins_same_reg_result.source.data(),
      static_cast<std::streamsize>(ins_same_reg_result.source.size()));
  output.write(
      ins_mask_discard_result.source.data(),
      static_cast<std::streamsize>(ins_mask_discard_result.source.size()));
  output.write(
      shared_program_result.source.data(),
      static_cast<std::streamsize>(shared_program_result.source.size()));
  output << R"MANIFEST(

#include "compiled_program.h"

static const PspCompiledGuestSpanV1 psprecomp_general_main_mixed_spans[] = {
  {UINT32_C(0x00001000), UINT32_C(0x00001020)}
};
static const PspCompiledManifestEntryV1
    psprecomp_general_main_mixed_entries[] = {
  {UINT32_C(901), UINT32_C(0),
   &psprecomp_general_main_mixed_compiled_block}
};
static const PspCompiledArtifactManifestV1
    psprecomp_general_main_mixed_artifacts[] = {
  {"general-main-mixed-artifact", PSPRECOMP_COMPILED_PROFILE_MAIN,
   UINT32_C(1), psprecomp_general_main_mixed_spans, UINT32_C(1), UINT32_C(0),
   psprecomp_general_main_mixed_entries}
};
static const PspCompiledProgramManifestV1
    psprecomp_general_main_mixed_program = {
  PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION,
  (uint32_t)sizeof(PspCompiledProgramManifestV1),
  UINT32_C(1), UINT32_C(0), psprecomp_general_main_mixed_artifacts
};

const PspCompiledProgramManifestV1 *
psprecomp_general_main_mixed_manifest(void) {
  return &psprecomp_general_main_mixed_program;
}

uint32_t psprecomp_general_main_mixed_invoke(
    uint32_t implementation_id, PspCompiledRuntime *runtime,
    PspCompiledExitV1 *exit, int *generated_result) {
  if (implementation_id != UINT32_C(901))
    return PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID;
  if (runtime == NULL || exit == NULL || generated_result == NULL)
    return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;
  *generated_result =
      psprecomp_generated_general_main_mixed_compiled(runtime, exit);
  return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;
}
)MANIFEST";
  if (!output) {
    std::cerr << "could not write generated C output\n";
    return 1;
  }
  return 0;
}
