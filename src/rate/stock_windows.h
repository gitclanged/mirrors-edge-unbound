#pragma once

namespace stock_windows {
// Called only when LandNormal gave the pawn a maximum acceleration pulse.
// No callback if the module is off or any script hook failed.
inline double (*landingTime)(void* pawn, double original, double walkDt);
}
