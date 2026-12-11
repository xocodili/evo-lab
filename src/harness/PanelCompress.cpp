// The panel's compressors (Kolmogorov, Panel.hpp). Each is optional at configure time
// (src/CMakeLists.txt): xz/LZMA (liblzma), zstd (libzstd) and bzip2 (libbz2), each at its
// strongest setting. PPMd is not here: no library for it is in the build (Paul's brief lists it
// "if available"). The sizes are whole compressed streams; the panel subtracts each one's framing
// (its size for a 1-byte input, minus 1; Panel.cpp kolmogorov()).

#include "harness/Panel.hpp"

#include <stdexcept>
#include <string>
#include <vector>

#if EVOLAB_PANEL_HAVE_LZMA
#include <lzma.h>
#endif
#if EVOLAB_PANEL_HAVE_ZSTD
#include <zstd.h>
#endif
#if EVOLAB_PANEL_HAVE_BZIP2
#include <bzlib.h>
#endif

namespace evolab::panel {

namespace {

#if EVOLAB_PANEL_HAVE_LZMA
// xz -9e: preset 9 with the extreme flag, no integrity check (a check is overhead, not content).
std::size_t xzSize(const std::uint8_t* data, std::size_t n) {
  std::vector<std::uint8_t> out(lzma_stream_buffer_bound(n));
  std::size_t pos = 0;
  static const std::uint8_t kEmpty = 0;
  const lzma_ret r = lzma_easy_buffer_encode(9 | LZMA_PRESET_EXTREME, LZMA_CHECK_NONE, nullptr,
                                             n ? data : &kEmpty, n, out.data(), &pos, out.size());
  if (r != LZMA_OK) {
    throw std::runtime_error("xz: compression failed");
  }
  return pos;
}
#endif

#if EVOLAB_PANEL_HAVE_ZSTD
// zstd --ultra -22 --long: level 22, long-distance matching on (window log 27, the CLI's --long).
std::size_t zstdSize(const std::uint8_t* data, std::size_t n) {
  ZSTD_CCtx* cctx = ZSTD_createCCtx();
  if (cctx == nullptr) {
    throw std::runtime_error("zstd: no context");
  }
  // Every return code checked (QA qa6 m2). At genome sizes (a few kB) level 22 gives the same
  // size as level 19 and the long window changes nothing (measured by QA qa6 on ind622: 1,725
  // bytes either way): the settings are the CLI's strongest, inert at this size, and said so in
  // the scorecard's settings (zstd_note).
  for (const auto& [param, value] :
       {std::pair<ZSTD_cParameter, int>{ZSTD_c_compressionLevel, 22},
        {ZSTD_c_enableLongDistanceMatching, 1},
        {ZSTD_c_windowLog, 27}}) {
    const std::size_t set = ZSTD_CCtx_setParameter(cctx, param, value);
    if (ZSTD_isError(set)) {
      ZSTD_freeCCtx(cctx);
      throw std::runtime_error(std::string("zstd: parameter refused: ") +
                               ZSTD_getErrorName(set));
    }
  }
  std::vector<std::uint8_t> out(ZSTD_compressBound(n));
  static const std::uint8_t kEmpty = 0;
  const std::size_t r = ZSTD_compress2(cctx, out.data(), out.size(), n ? data : &kEmpty, n);
  ZSTD_freeCCtx(cctx);
  if (ZSTD_isError(r)) {
    throw std::runtime_error("zstd: compression failed");
  }
  return r;
}
#endif

#if EVOLAB_PANEL_HAVE_BZIP2
// bzip2 -9: 900 kB blocks, default work factor.
std::size_t bzip2Size(const std::uint8_t* data, std::size_t n) {
  unsigned int len = static_cast<unsigned int>(n + n / 100 + 600);
  std::vector<char> out(len);
  static char kEmpty = 0;
  const int r = BZ2_bzBuffToBuffCompress(
      out.data(), &len, n ? const_cast<char*>(reinterpret_cast<const char*>(data)) : &kEmpty,
      static_cast<unsigned int>(n), 9, 0, 0);
  if (r != BZ_OK) {
    throw std::runtime_error("bzip2: compression failed");
  }
  return len;
}
#endif

std::vector<Compressor> makeCompressors() {
  std::vector<Compressor> cs;
#if EVOLAB_PANEL_HAVE_LZMA
  cs.push_back({"xz", lzma_version_string(), "preset9e-nocheck", xzSize, true});
#endif
#if EVOLAB_PANEL_HAVE_ZSTD
  cs.push_back({"zstd", ZSTD_versionString(), "level22-long27", zstdSize, true});
#endif
#if EVOLAB_PANEL_HAVE_BZIP2
  {
    std::string v = BZ2_bzlibVersion();
    v = v.substr(0, v.find(','));
    // Not in the conditional minimum (QA qa6 m3); its C(x) counts.
    cs.push_back({"bzip2", v, "level9", bzip2Size, false});
  }
#endif
  return cs;
}

}  // namespace

const std::vector<Compressor>& compressors() {
  static const std::vector<Compressor> cs = makeCompressors();
  return cs;
}

}  // namespace evolab::panel
