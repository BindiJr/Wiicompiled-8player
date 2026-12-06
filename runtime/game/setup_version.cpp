// Compiled per user rather than into the shared runtime archive.
// The version on the first line of console.log: MKW_SETUP_VERSION when the build passes one, else
// this checkout's version and commit (cmake/BuildStamp.cmake). Empty: main.cpp falls back to the
// installer's build-fingerprint.json.
#if !defined(MKW_SETUP_VERSION) && defined(MKW_HAS_BUILD_STAMP)
#include "mkw_build_stamp.h"
#endif

extern const char* const kMkwSetupVersion =
#if defined(MKW_SETUP_VERSION)
    MKW_SETUP_VERSION;
#elif defined(MKW_BUILD_STAMP)
    MKW_BUILD_STAMP;
#else
    "";
#endif
