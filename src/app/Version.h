#pragma once
// The version, in one place: the exe's VERSIONINFO (res/app.rc), app::kVersionA, and the
// setup and zip names (installer/ideOverlay.iss and build.ps1 read it from the built exe).
// Plain #defines, since the resource compiler reads this file too.
#define IDEO_VERSION_MAJOR 0
#define IDEO_VERSION_MINOR 11
#define IDEO_VERSION_PATCH 0
#define IDEO_VERSION_TEXT "0.11.0"  // the three numbers above
