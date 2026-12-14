// A lightweight mapping of the Gloop status helpers used by the portable
// subset to the same Abseil status type, without pulling in protobuf.
#pragma once
#include "absl/status/status.h"
#include "absl/status/status_builder.h"
#include "absl/status/status_macros.h"
namespace util {
inline auto InvalidArgumentErrorBuilder() {
  return absl::StatusBuilder(absl::StatusCode::kInvalidArgument);
}
}  // namespace util
#define RET_CHECK(cond) \
  if (cond) {           \
  } else                \
    return absl::StatusBuilder(absl::StatusCode::kInternal) << #cond
#define RET_CHECK_EQ(a, b) RET_CHECK((a) == (b))
#define RET_CHECK_NE(a, b) RET_CHECK((a) != (b))
#define RET_CHECK_LE(a, b) RET_CHECK((a) <= (b))
#define RET_CHECK_LT(a, b) RET_CHECK((a) < (b))
#define RET_CHECK_GE(a, b) RET_CHECK((a) >= (b))
#define RET_CHECK_GT(a, b) RET_CHECK((a) > (b))
#define RET_QCHECK RET_CHECK
#define RET_QCHECK_EQ RET_CHECK_EQ
#define RET_QCHECK_NE RET_CHECK_NE
#define RET_QCHECK_LE RET_CHECK_LE
#define RET_QCHECK_LT RET_CHECK_LT
#define RET_QCHECK_GT RET_CHECK_GT
#define RET_QCHECK_GE RET_CHECK_GE
