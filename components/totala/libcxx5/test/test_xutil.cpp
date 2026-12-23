/* SPDX-License-Identifier: MIT */
/*
 * The case of src/network/unit_sync.cpp and src/units/units.cpp: the file
 * defines _XUTILITY_ and _ALGORITHM_ and supplies those headers' contents
 * itself. The containers must then use the file's versions.
 */
#include <utility>

static int g_copies, g_fills, g_backs;

#define _XUTILITY_
namespace std {
template<class _II, class _OI>
inline _OI __stdcall copy(_II _F, _II _L, _OI _X)
{
    ++g_copies;
    for (; _F != _L; ++_X, ++_F)
        *_X = *_F;
    return (_X);
}
template<class _BI1, class _BI2>
inline _BI2 __stdcall copy_backward(_BI1 _F, _BI1 _L, _BI2 _X)
{
    ++g_backs;
    while (_F != _L)
        *--_X = *--_L;
    return (_X);
}
template<class _FI, class _Ty>
inline void __stdcall fill(_FI _F, _FI _L, const _Ty& _X)
{
    ++g_fills;
    for (; _F != _L; ++_F)
        *_F = _X;
}
template<class _Ty>
inline void __stdcall swap(_Ty& _X, _Ty& _Y)
{
    _Ty _Tmp = _X;
    _X = _Y, _Y = _Tmp;
}
}

#include <vector>
#include <map>
#include <list>
#include <memory>
#include <yvals.h>
#include <iterator>
#include <xutility>

#define _ALGORITHM_
namespace std {
const int _SORT_MAX = 16;
template<class _FI1, class _FI2>
inline void __stdcall iter_swap(_FI1 _X, _FI2 _Y)
{
    swap(*_X, *_Y);
}
}
#include <algorithm>

#include "test.h"

/* A type of this file's own: the linker keeps one copy of each instantiation. */
struct Cell {
    int v;
};

extern "C" int __cdecl libcxx5_test_xutil(void)
{
    int start = g_checks;
    std::vector<Cell> v;
    v.reserve(8);
    for (int i = 0; i < 4; i++) {
        Cell c = { i };
        v.push_back(c);
    }
    g_copies = g_fills = g_backs = 0;
    Cell nine = { 9 };
    v.insert(v.begin() + 1, 2, nine);
    CHECK(g_backs == 1 && g_fills == 1 && v.size() == 6 && v[1].v == 9 && v[3].v == 1);
    v.erase(v.begin());
    CHECK(g_copies == 1 && v[0].v == 9 && v.size() == 5);
    Cell a = { 1 }, b = { 2 };
    std::iter_swap(&a, &b);
    CHECK(a.v == 2 && b.v == 1 && std::_SORT_MAX == 16);
    std::map<int, Cell> m;
    m[1] = a;
    std::list<Cell> l;
    l.push_back(b);
    CHECK(m.size() == 1 && l.size() == 1);
    return g_checks - start;
}
