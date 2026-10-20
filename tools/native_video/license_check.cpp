#include "../../runtime/src/native_video/h264_decoder.hpp"

#include <iostream>
#include <string>

namespace {

using psprecomp::native_video::DecoderBuildInfo;
using psprecomp::native_video::H264Decoder;

constexpr const char* kSafeConfiguration =
    "--disable-gpl --disable-version3 --disable-nonfree";

DecoderBuildInfo build_info(const std::string& avcodec_configuration,
                            const std::string& avutil_configuration) {
  return {1U, 1U, avcodec_configuration, "LGPL version 2.1 or later",
          avutil_configuration, "LGPL version 2.1 or later"};
}

bool expect(const bool actual, const bool wanted, const char* name) {
  if (actual == wanted) return true;
  std::cerr << "license qualification case failed: " << name << '\n';
  return false;
}

}  // namespace

int main() {
  bool ok = true;
  ok &= expect(H264Decoder::license_is_lgpl_only(
                   build_info(kSafeConfiguration, kSafeConfiguration)),
               true, "safe LGPL configuration");
  ok &= expect(H264Decoder::license_is_lgpl_only(build_info(
                   "--disable-gpl --disable-version3 --disable-nonfree --enable-gpl",
                   kSafeConfiguration)),
               false, "LGPL string with enabled GPL");
  ok &= expect(H264Decoder::license_is_lgpl_only(build_info(
                   "--disable-gpl --disable-version3 --disable-nonfree --enable-version3",
                   kSafeConfiguration)),
               false, "LGPL string with enabled version 3");
  ok &= expect(H264Decoder::license_is_lgpl_only(build_info(
                   "--disable-gpl --disable-version3 --disable-nonfree --enable-nonfree",
                   kSafeConfiguration)),
               false, "LGPL string with enabled nonfree");
  return ok ? 0 : 1;
}
