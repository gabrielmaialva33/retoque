#pragma once

// The standalone forwarder must not pull in the proxy's hooks or global state.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d12.h>
