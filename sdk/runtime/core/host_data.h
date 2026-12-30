#pragma once
// The renderers are DLLs beside the executable (gpu/renderer_module.h) that call its functions through its import library.
// A variable they share with it needs more than that: these words make it the executable's own in both. A plain inline
// variable in a header would be a second one in each DLL.
//   extern XBE_HOST_DATA int g_a;                 in place of  extern int g_a;
//   XBE_HOST_INLINE int g_b XBE_HOST_INIT(= 1);   in place of  inline int g_b = 1;  named in gpu/renderer_modules.cpp too
#ifdef XBE_RENDERER_MODULE
#define XBE_HOST_DATA __declspec(dllimport)
#define XBE_HOST_INLINE extern __declspec(dllimport)
#define XBE_HOST_INIT(...)
#else
#define XBE_HOST_DATA
#define XBE_HOST_INLINE inline
#define XBE_HOST_INIT(...) __VA_ARGS__
#endif
