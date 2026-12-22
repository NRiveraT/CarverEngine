#pragma once

#include <carver/Layout.h>

namespace cave::carver {

// One editor transaction. An unsupported transfer leaves the authored layer
// untouched and returns its owner ID for the editor to report.
struct ProjectionReport {
  size_t transferred=0, skipped=0;
  uint32_t firstSkipped=0;
};
ProjectionReport ReprojectSculpts(const Layout& before,Layout& after);

} // namespace cave::carver
