/* SPDX-License-Identifier: MIT */
/* std::_Lockit. The game includes this header for it. */
#ifndef _YVALS
#define _YVALS

#pragma pack(push, 8)

namespace std {

/*
 * The 1997 library took one global lock in this object while it touched
 * data shared by all containers of a type. This library takes no lock.
 */
class _Lockit {
public:
    _Lockit() {}
    ~_Lockit() {}
};

}

#pragma pack(pop)

#endif
