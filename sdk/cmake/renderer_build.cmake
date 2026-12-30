# renderer_build.h: one hash of the headers the executable and its renderers' DLLs share
set(sums "")
foreach(file ${FILES})
    file(SHA256 ${file} sum)
    string(APPEND sums ${sum})
endforeach()
string(SHA256 all "${sums}")
file(WRITE ${OUT} "#pragma once\n#define XBE_RENDERER_BUILD \"${all}\"\n")
