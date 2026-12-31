#pragma once
// installer/version.bat also reads this line for the Windows version resources.
#define UB_VERSION "0.95.0"
#define UB_WIDE_IMPL(x) L##x
#define UB_WIDE(x) UB_WIDE_IMPL(x)
