/* SPDX-License-Identifier: MIT */
/*
 * Run-time test of the port's C++ library, compiled as the game is (clang,
 * Microsoft C++ ABI). It checks the object layouts the game depends on,
 * the growth rules of vector, and each container and algorithm.
 */

/* A hook like the game's, declared before <vector> as the game does. */
struct Hooked;
extern int g_hookCalls;
namespace std {
inline void _Construct(Hooked** dest, Hooked* const& src)
{
    ++g_hookCalls;
    *dest = src;
}
}

/* The game includes the library while its own structs are packed. */
#pragma pack(push, 1)
#include <vector>
#include <list>
#include <map>
#include <set>
#include <string>
#include <algorithm>
#include <functional>
#include <iterator>
#include <memory>
#include <utility>
#include <new>
#include <new.h>
#include <iostream>
#include <xutility>
#include <xmemory>
#include <xtree>
#include <xstring>
#include <yvals.h>
#include <cstdlib>
#include <cstddef>
#include <cstring>
#include <cstdio>
#include <climits>

struct PackedHolder {
    char tag;
    std::vector<int> v;
    std::list<int> l;
    std::map<int, int> m;
    std::string s;
    int after;
};
#pragma pack(pop)

#include "test.h"

int g_checks;
int g_hookCalls;

void* __cdecl operator new(unsigned int n) { return t_alloc(n); }
void __cdecl operator delete(void* p) { t_free(p); }
void* __cdecl operator new[](unsigned int n) { return t_alloc(n); }
void __cdecl operator delete[](void* p) { t_free(p); }

/* ---- layouts ---------------------------------------------------------- */

static_assert(sizeof(std::vector<int>) == 16, "vector is 16 bytes");
static_assert(sizeof(std::vector<char>) == 16, "vector is 16 bytes");
static_assert(sizeof(std::vector<std::vector<int> >) == 16, "vector is 16 bytes");
static_assert(sizeof(std::list<int>) == 12, "list is 12 bytes");
static_assert(sizeof(std::list<unsigned int>::iterator) == 4, "a list iterator is one pointer");
static_assert(sizeof(std::map<int, int>) == 16, "map is 16 bytes");
static_assert(sizeof(std::map<int, int>::_Imp) == 16, "_Tree is 16 bytes");
static_assert(sizeof(std::map<int, int>::iterator) == 4, "a tree iterator is one pointer");
static_assert(sizeof(std::map<int, int>::const_iterator) == 4, "a tree iterator is one pointer");
static_assert(sizeof(std::pair<std::map<int, int>::iterator, bool>) == 8, "insert result is 8 bytes");
static_assert(sizeof(std::string) == 16, "string is 16 bytes");
static_assert(sizeof(std::allocator<int>) == 1, "the allocator is empty");
static_assert(sizeof(std::less<int>) == 1, "less is empty");
static_assert(sizeof(std::pair<char, int>) == 8, "pair is not packed");
static_assert(sizeof(PackedHolder) == 1 + 16 + 12 + 16 + 16 + 4, "containers keep their size in a packed struct");
static_assert(sizeof(std::vector<int>::size_type) == 4, "size_type is 32 bits");

struct Wide {
    double d;
    char c;
};

struct VectorView : std::vector<int> {
    static void Check()
    {
        VectorView v;
        char* base = (char*)&v;
        CHECK((char*)&v.allocator == base);
        CHECK((char*)&v._First == base + 4);
        CHECK((char*)&v._Last == base + 8);
        CHECK((char*)&v._End == base + 12);
        CHECK(v._First == 0 && v._Last == 0 && v._End == 0);
    }
};

struct ListView : std::list<int> {
    static void Check()
    {
        ListView l;
        char* base = (char*)&l;
        CHECK((char*)&l.allocator == base);
        CHECK((char*)&l._Head == base + 4);
        CHECK((char*)&l._Size == base + 8);
        CHECK(l._Head->_Next == l._Head && l._Head->_Prev == l._Head);
        l.push_back(7);
        l.push_back(8);
        _Nodeptr first = l._Head->_Next;
        CHECK((char*)&first->_Next == (char*)first);
        CHECK((char*)&first->_Prev == (char*)first + 4);
        CHECK((char*)&first->_Value == (char*)first + 8);
        CHECK(sizeof(_Node) == 12);
        CHECK(first->_Value == 7 && first->_Next->_Value == 8);
        CHECK(first->_Next->_Next == l._Head && l._Head->_Prev == first->_Next);
        CHECK(first->_Prev == l._Head);
    }
};

typedef std::map<int, Wide> WideMap;
struct WideTreeView : WideMap::_Imp {
    WideTreeView() : WideMap::_Imp(std::less<int>(), false) {}
    static void Check()
    {
        WideTreeView t;
        char* base = (char*)&t;
        CHECK((char*)&t.allocator == base);
        CHECK((char*)&t.key_compare == base + 1);
        CHECK((char*)&t._Head == base + 4);
        CHECK((char*)&t._Multi == base + 8);
        CHECK((char*)&t._Size == base + 12);
        /* Three pointers, the value at +0xc, the colour behind it. */
        _Nodeptr n = t._Head;
        CHECK((char*)&n->_Left == (char*)n);
        CHECK((char*)&n->_Parent == (char*)n + 4);
        CHECK((char*)&n->_Right == (char*)n + 8);
        CHECK((char*)&n->_Value == (char*)n + 16);  /* a double inside: aligned to 8 */
        CHECK(sizeof(_Redbl) == 4);
    }
};

/* The node of the game's map<unsigned, 16-byte value> is 0x24 bytes. */
struct Entry16 {
    int w[4];
};
typedef std::map<unsigned int, Entry16> EntryMap;
struct EntryTreeView : EntryMap::_Imp {
    static void Check()
    {
        CHECK(sizeof(_Node) == 0x24);
        CHECK(sizeof(value_type) == 0x14);
        static char raw[sizeof(_Node)];
        _Node* n = (_Node*)raw;
        CHECK((char*)&n->_Value - (char*)n == 0xc);
        CHECK((char*)&n->_Color - (char*)n == 0x20);
        CHECK(_Red == 0 && _Black == 1);
    }
};

/* ---- an element that counts its lives --------------------------------- */

struct Counted {
    static int live;
    int v;
    explicit Counted(int x) : v(x) { ++live; }
    Counted(const Counted& o) : v(o.v) { ++live; }
    ~Counted() { --live; }
    Counted& operator=(const Counted& o)
    {
        v = o.v;
        return *this;
    }
};
int Counted::live;

/* The game instantiates whole classes, for a type with no default constructor too. */
template class std::vector<Counted>;
template class std::basic_string<char, std::char_traits<char>, std::allocator<char> >;
template class std::_Tree<unsigned int, std::pair<const unsigned int, Entry16>, std::map<unsigned int, Entry16>::_Kfn, std::less<unsigned int>, std::allocator<Entry16> >;

typedef std::basic_string<char, std::char_traits<char>, std::allocator<char> > String;
template void String::_Tidy(bool);
template String& String::erase(String::size_type, String::size_type);
template void String::_Eos(String::size_type);
template bool String::_Grow(String::size_type, bool);
template void String::_Copy(String::size_type);
template void String::_Split();
template String& String::assign(const String&, String::size_type, String::size_type);

/* ---- the member addresses the game takes, with its exact types -------- */

typedef std::vector<Counted> CountedVector;
typedef void (CountedVector::*InsertNFn)(CountedVector::iterator, CountedVector::size_type, const Counted&);
typedef CountedVector::iterator (CountedVector::*InsertFn)(CountedVector::iterator, const Counted&);
typedef CountedVector::iterator (CountedVector::*EraseRangeFn)(CountedVector::iterator, CountedVector::iterator);
typedef void (CountedVector::*ResizeFn)(unsigned int, const Counted&);
typedef void (CountedVector::*ReserveFn)(unsigned int);
typedef unsigned int (CountedVector::*SizeFn)() const;
typedef CountedVector& (CountedVector::*AssignFn)(const CountedVector&);
typedef void (CountedVector::*DestroyFn)(Counted*, Counted*);
typedef Counted* (CountedVector::*UcopyFn)(const Counted*, const Counted*, Counted*);
typedef void (CountedVector::*UfillFn)(Counted*, unsigned int, const Counted&);

InsertNFn g_insertN = &CountedVector::insert;
InsertFn g_insert = &CountedVector::insert;
EraseRangeFn g_eraseRange = &CountedVector::erase;
ResizeFn g_resize = &CountedVector::resize;
ReserveFn g_reserve = &CountedVector::reserve;
SizeFn g_size = &CountedVector::size;
SizeFn g_capacity = &CountedVector::capacity;
AssignFn g_assign = &CountedVector::operator=;

struct DestroyAccess : CountedVector {
    static DestroyFn fn;
};
DestroyFn DestroyAccess::fn = &DestroyAccess::_Destroy;
struct UcopyAccess : CountedVector {
    static UcopyFn fn;
};
UcopyFn UcopyAccess::fn = &UcopyAccess::_Ucopy;
struct UfillAccess : CountedVector {
    static UfillFn fn;
};
UfillFn UfillAccess::fn = &UfillAccess::_Ufill;

typedef std::allocator<Counted> CountedAlloc;
void (CountedAlloc::*g_allocDeallocate)(void*, unsigned int) = &CountedAlloc::deallocate;
void (CountedAlloc::*g_allocConstruct)(Counted*, const Counted&) = &CountedAlloc::construct;
void (CountedAlloc::*g_allocDestroy)(Counted*) = &CountedAlloc::destroy;

typedef std::list<int> IntList;
IntList::iterator (IntList::*g_listErase)(IntList::iterator) = &IntList::erase;
IntList::iterator (IntList::iterator::*g_listPostInc)(int) = &IntList::iterator::operator++;

typedef std::map<unsigned int, Entry16>::_Imp EntryTree;
EntryTree::iterator (EntryTree::*g_treeErase)(EntryTree::iterator, EntryTree::iterator) = &EntryTree::erase;
void (EntryTree::iterator::*g_treeInc)() = &EntryTree::iterator::_Inc;
void (EntryTree::iterator::*g_treeDec)() = &EntryTree::iterator::_Dec;

/* An explicit specialisation of destroy, as src/network/unit_sync.cpp has. */
struct Special {
    int v;
};
int g_specialDestroys;
namespace std {
template<> inline void allocator<Special>::destroy(Special*)
{
    ++g_specialDestroys;
}
}

/* An allocator with only the members the game's FreedBlockAllocator has. */
int g_ownAllocs;
class OwnAllocator {
public:
    typedef unsigned int size_type;
    typedef int difference_type;
    typedef Counted* pointer;
    typedef const Counted* const_pointer;
    typedef Counted& reference;
    typedef const Counted& const_reference;
    typedef Counted value_type;

    pointer allocate(size_type n, const void* = 0)
    {
        ++g_ownAllocs;
        return (pointer)t_alloc(n * sizeof(value_type));
    }
    void deallocate(pointer p, size_type)
    {
        if (p != 0)
            t_free(p);
    }
    void construct(pointer p, const value_type& v) { std::_Construct(p, v); }
    void destroy(pointer p) { p->~Counted(); }
    size_type max_size() const { return (size_type)(-1) / sizeof(value_type); }
};

/* ---- vector ----------------------------------------------------------- */

static bool Holds(const std::vector<int>& v, const int* want, unsigned n)
{
    if (v.size() != n)
        return false;
    for (unsigned i = 0; i < n; i++)
        if (v[i] != want[i])
            return false;
    return true;
}

static std::vector<int>* g_atVector;
static void __cdecl AtPastEnd() { g_atVector->at(g_atVector->size()); }
static void __cdecl AtInside() { g_atVector->at(g_atVector->size() - 1); }

static void TestVector()
{
    int before = t_live();
    {
        /* push_back: capacity 1, 2, 4, 8, ...; the storage holds exactly that. */
        std::vector<int> v;
        CHECK(v.size() == 0 && v.capacity() == 0 && v.empty());
        CHECK(v.begin() == 0 && v.end() == 0);
        unsigned want = 0;
        for (int i = 0; i < 100; i++) {
            if (v.size() == v.capacity())
                want = want == 0 ? 1 : want * 2;
            v.push_back(i);
            CHECK(v.capacity() == want);
        }
        CHECK(v.capacity() == 128 && t_last_bytes() == 128 * sizeof(int));
        CHECK(v.front() == 0 && v.back() == 99 && v[42] == 42 && v.at(7) == 7);
        v.pop_back();
        CHECK(v.size() == 99 && v.back() == 98 && v.capacity() == 128);

        /* reserve: exact, and never down. */
        v.reserve(10);
        CHECK(v.capacity() == 128);
        v.reserve(300);
        CHECK(v.capacity() == 300 && v.size() == 99 && v[98] == 98);

        /* clear and erase keep the storage. */
        const int* storage = v.begin();
        v.clear();
        CHECK(v.empty() && v.capacity() == 300 && v.begin() == storage);
    }
    {
        /* insert of m with no room: capacity = size + max(size, m). */
        std::vector<int> v;
        v.insert(v.end(), 3, 5);
        CHECK(v.capacity() == 3 && v.size() == 3);
        v.insert(v.begin() + 1, 1, 6);  /* 3 + max(3, 1) */
        CHECK(v.capacity() == 6 && v.size() == 4);
        v.insert(v.end(), 10, 7);       /* 4 + max(4, 10) */
        CHECK(v.capacity() == 14 && v.size() == 14);
        v.insert(v.begin(), 0, 9);      /* nothing to do */
        CHECK(v.capacity() == 14 && v.size() == 14);
        const int want[] = { 5, 6, 5, 5, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7 };
        CHECK(Holds(v, want, 14));
    }
    {
        /* insert with room: both in-place cases, and the single form. */
        std::vector<int> v;
        v.reserve(16);
        for (int i = 0; i < 6; i++)
            v.push_back(i);
        const int* storage = v.begin();
        v.insert(v.begin() + 4, 5, 9);  /* reaches past the old end */
        const int a[] = { 0, 1, 2, 3, 9, 9, 9, 9, 9, 4, 5 };
        CHECK(Holds(v, a, 11) && v.begin() == storage && v.capacity() == 16);
        v.insert(v.begin() + 1, 2, 8);  /* fits before the old end */
        const int b[] = { 0, 8, 8, 1, 2, 3, 9, 9, 9, 9, 9, 4, 5 };
        CHECK(Holds(v, b, 13) && v.begin() == storage);
        std::vector<int>::iterator it = v.insert(v.begin() + 3, 7);
        CHECK(it == v.begin() + 3 && *it == 7 && v.size() == 14 && v[4] == 1);
        it = v.insert(v.begin(), 6);    /* 14 of 16 used: still in place */
        CHECK(it == v.begin() && v.begin() == storage && v.size() == 15);

        /* erase: one, a range, and what they return. */
        it = v.erase(v.begin());
        CHECK(it == v.begin() && *it == 0 && v.size() == 14);
        it = v.erase(v.begin() + 1, v.begin() + 4);
        const int c[] = { 0, 1, 2, 3, 9, 9, 9, 9, 9, 4, 5 };
        CHECK(Holds(v, c, 11) && *it == 1);
        it = v.erase(v.end() - 1);
        CHECK(it == v.end() && v.size() == 10);

        /* resize both ways. */
        v.resize(3, 0);
        CHECK(v.size() == 3 && v[2] == 2 && v.capacity() == 16);
        v.resize(5, 4);
        const int d[] = { 0, 1, 2, 4, 4 };
        CHECK(Holds(v, d, 5));
        v.resize(7);
        CHECK(v.size() == 7 && v[6] == 0);

        /* Range forms, used by the harness. */
        const int src[] = { 10, 11, 12 };
        v.assign(src, src + 3);
        CHECK(Holds(v, src, 3));
        v.insert(v.begin() + 1, src, src + 2);
        const int e[] = { 10, 10, 11, 11, 12 };
        CHECK(Holds(v, e, 5));
    }
    {
        /* Construction with a count; copies have capacity == size. */
        std::vector<int> v(5, 3);
        CHECK(v.size() == 5 && v.capacity() == 5 && v[4] == 3);
        std::vector<int> z(4);
        CHECK(z.size() == 4 && z[0] == 0 && z[3] == 0);
        v.reserve(40);
        std::vector<int> c(v);
        CHECK(c.size() == 5 && c.capacity() == 5 && c[0] == 3);
        std::vector<int> none;
        std::vector<int> cn(none);
        CHECK(cn.size() == 0 && cn.capacity() == 0);

        /* Assignment: shorter source, source that fits, source that does not. */
        std::vector<int> t(8, 1);
        const int* storage = t.begin();
        t = c;
        CHECK(t.size() == 5 && t.capacity() == 8 && t.begin() == storage && t[4] == 3);
        t.pop_back();
        t.pop_back();
        std::vector<int> seven(7, 2);
        t = seven;
        CHECK(t.size() == 7 && t.capacity() == 8 && t.begin() == storage && t[6] == 2);
        std::vector<int> twenty(20, 6);
        twenty.reserve(50);
        t = twenty;
        CHECK(t.size() == 20 && t.capacity() == 20 && t[19] == 6);
        t = t;
        CHECK(t.size() == 20);

        g_atVector = &t;
        CHECK(t_catches(AtPastEnd) == 1);
        CHECK(t_catches(AtInside) == 0);
    }
    CHECK(t_live() == before);

    /* Every element constructed is destroyed once. */
    {
        CountedVector v;
        for (int i = 0; i < 37; i++)
            v.push_back(Counted(i));
        CHECK(Counted::live == 37);
        v.insert(v.begin() + 5, 9, Counted(100));
        CHECK(Counted::live == 46 && v[4].v == 4 && v[5].v == 100 && v[13].v == 100 && v[14].v == 5);
        v.reserve(200);
        v.insert(v.begin() + 40, 30, Counted(200));
        v.insert(v.begin() + 2, 3, Counted(300));
        CHECK(Counted::live == 79 && v[2].v == 300 && v[5].v == 2 && v.back().v == 36);
        v.erase(v.begin() + 1, v.begin() + 20);
        CHECK(Counted::live == 60);
        v.resize(10, Counted(0));
        CHECK(Counted::live == 10);
        v.resize(25, Counted(1));
        CHECK(Counted::live == 25);
        CountedVector w(v);
        CHECK(Counted::live == 50);
        w.erase(w.begin());
        v = w;
        w.resize(40, Counted(2));
        v = w;
        CountedVector big(100, Counted(3));
        v = big;
        CHECK(Counted::live == 40 + 100 + 100);
        ((&v)->*g_insertN)(v.begin(), 2, Counted(4));
        CHECK(((&v)->*g_size)() == 102 && v[0].v == 4);
        std::vector<CountedVector> nest;
        nest.push_back(v);
        nest.push_back(w);
        nest.insert(nest.begin(), 3, big);
        nest.erase(nest.begin() + 1);
        CHECK(nest.size() == 4 && nest[3].size() == 40 && nest[2].size() == 102 && nest[0][99].v == 3);
        nest.resize(1);
        CHECK(Counted::live == 102 + 40 + 100 + 100);
    }
    CHECK(Counted::live == 0);
    {
        std::vector<Counted, OwnAllocator> v;
        g_ownAllocs = 0;
        for (int i = 0; i < 9; i++)
            v.push_back(Counted(i));
        CHECK(g_ownAllocs == 5 && v.size() == 9 && v.capacity() == 16 && Counted::live == 9);
        v.erase(v.begin(), v.begin() + 4);
        CHECK(v[0].v == 4 && Counted::live == 5);
    }
    CHECK(Counted::live == 0);
    {
        /* The hook declared before <vector> builds the elements. */
        std::vector<Hooked*> v;
        g_hookCalls = 0;
        v.push_back((Hooked*)0);
        v.push_back((Hooked*)4);
        CHECK(g_hookCalls == 3 && v[1] == (Hooked*)4);
        std::vector<Special> s(3);
        s.erase(s.begin());
        CHECK(g_specialDestroys == 1);
    }
    CHECK(g_specialDestroys == 3);
    CHECK(t_live() == before);
}

/* ---- list ------------------------------------------------------------- */

struct DerivedList : std::list<int> {};

static void TestList()
{
    int before = t_live();
    {
        IntList l;
        CHECK(l.empty() && l.size() == 0 && l.begin() == l.end());
        for (int i = 0; i < 5; i++)
            l.push_back(i);
        l.insert(l.begin(), -1);
        CHECK(l.size() == 6 && l.front() == -1 && *--l.end() == 4);
        int n = -1;
        for (IntList::iterator it = l.begin(); it != l.end(); ++it)
            CHECK(*it == n++);
        IntList::iterator it = l.begin();
        ++it;
        ++it;
        IntList::iterator kept = it;
        it = l.insert(it, 50);  /* before the 1 */
        CHECK(*it == 50 && *kept == 1 && l.size() == 7);
        it = (l.*g_listErase)(it);
        CHECK(it == kept && *it == 1 && l.size() == 6);
        IntList::iterator old = (it.*g_listPostInc)(0);
        CHECK(*old == 1 && *it == 2);
        --it;
        CHECK(*it == 1);
        l.pop_front();
        l.erase(--l.end());
        CHECK(l.front() == 0 && *--l.end() == 3 && l.size() == 4);

        IntList c(l);
        CHECK(c.size() == 4 && c.front() == 0 && *--c.end() == 3);
        c.push_back(9);
        c.push_back(10);
        l = c;
        CHECK(l.size() == 6 && *--l.end() == 10);
        c.erase(c.begin(), c.end());
        c.push_back(77);
        l = c;
        CHECK(l.size() == 1 && l.front() == 77);
        const IntList& cl = l;
        IntList::const_iterator ci = cl.begin();
        CHECK(*ci == 77 && ++ci == cl.end());
        it = l.erase(l.begin(), l.end());
        CHECK(it == l.end() && l.empty());

        std::list<unsigned int> u;
        u.push_back(4000000000u);
        CHECK(u.front() == 4000000000u);
        DerivedList d;
        d.push_back(1);
        CHECK(d.size() == 1);
    }
    CHECK(t_live() == before);
}

/* ---- map and _Tree ---------------------------------------------------- */

typedef std::map<int, int> IntMap;

struct IntMapView : IntMap {
    _Imp& Tree() { return _Tr; }
};

/* Walks the tree of a map and checks every rule the game's own trees keep. */
struct IntTreeView : IntMap::_Imp {
    static int Black(_Nodeptr n, _Nodeptr parent, int* count, bool* ok)
    {
        if (n == _Nil)
            return 1;
        ++*count;
        if (n->_Parent != parent)
            *ok = false;
        if (n->_Color == _Red && (n->_Left->_Color == _Red || n->_Right->_Color == _Red))
            *ok = false;
        if (n->_Left != _Nil && !(n->_Left->_Value.first < n->_Value.first))
            *ok = false;
        if (n->_Right != _Nil && !(n->_Value.first < n->_Right->_Value.first))
            *ok = false;
        int l = Black(n->_Left, n, count, ok);
        int r = Black(n->_Right, n, count, ok);
        if (l != r)
            *ok = false;
        return l + (n->_Color == _Black ? 1 : 0);
    }

    bool Valid()
    {
        bool ok = true;
        int count = 0;
        if (_Nil == 0 || _Nil->_Color != _Black || _Nil->_Left != 0 || _Nil->_Right != 0)
            return false;
        if (_Head->_Color != _Red || _Multi)
            return false;
        _Nodeptr root = _Head->_Parent;
        if (root == _Nil)
            return _Head->_Left == _Head && _Head->_Right == _Head && _Size == 0;
        if (root->_Color != _Black)
            ok = false;
        Black(root, _Head, &count, &ok);
        if (_Head->_Left != _Min(root) || _Head->_Right != _Max(root))
            ok = false;
        return ok && (unsigned)count == _Size;
    }

    static bool NilGone() { return _Nil == 0 && _Nilrefs == 0; }
    static unsigned Refs() { return _Nilrefs; }
};

static bool ValidTree(IntMap& m)
{
    return ((IntTreeView&)((IntMapView&)m).Tree()).Valid();
}

/* Constructed before main, as the game's static map is. */
static IntMap s_staticMap;

static unsigned g_seed = 12345;
static unsigned Next()
{
    g_seed = g_seed * 1103515245u + 12345u;
    return (g_seed >> 16) & 0x7fff;
}

static void TestMap()
{
    CHECK(s_staticMap.empty() && s_staticMap.begin() == s_staticMap.end());
    CHECK(ValidTree(s_staticMap));
    unsigned refs = IntTreeView::Refs();  /* the static map and the caller's */
    CHECK(refs == 2);
    int before = t_live();
    {
        IntMap m;
        CHECK(m.empty() && m.size() == 0 && m.begin() == m.end() && ValidTree(m));
        CHECK(m.find(3) == m.end());
        CHECK(IntTreeView::Refs() == refs + 1);
        m[5] = 50;
        m[1] = 10;
        m[9] = 90;
        m[5] = 55;
        CHECK(m.size() == 3 && m[1] == 10 && m[5] == 55 && m[9] == 90 && ValidTree(m));
        CHECK(m[7] == 0 && m.size() == 4);
        std::pair<IntMap::iterator, bool> r = m.insert(IntMap::value_type(3, 30));
        CHECK(r.second && r.first->first == 3 && r.first->second == 30);
        r = m.insert(IntMap::value_type(3, 31));
        CHECK(!r.second && r.first->second == 30 && m.size() == 5);
        const int keys[] = { 1, 3, 5, 7, 9 };
        int i = 0;
        for (IntMap::iterator it = m.begin(); it != m.end(); ++it)
            CHECK(it->first == keys[i++]);
        CHECK(i == 5);
        IntMap::iterator back = m.end();
        for (i = 4; i >= 0; i--) {
            --back;
            CHECK((*back).first == keys[i]);
        }
        CHECK(back == m.begin());
        IntMap::const_iterator found = m.find(7);
        CHECK(found != m.end() && found->second == 0);
        const IntMap& cm = m;
        CHECK(cm.find(9)->second == 90 && cm.find(8) == cm.end() && cm.begin()->first == 1);
        IntMap::_Imp& t = ((IntMapView&)m).Tree();
        CHECK(t.lower_bound(4)->first == 5 && t.lower_bound(5)->first == 5);
        CHECK(t.upper_bound(5)->first == 7 && t.upper_bound(9) == t.end());
        CHECK(t.lower_bound(10) == t.end() && t.lower_bound(0) == t.begin());
        CHECK(m.erase(4) == 0 && m.erase(5) == 1 && m.size() == 4 && m.find(5) == m.end());
        IntMap::iterator next = m.erase(m.find(1));
        CHECK(next->first == 3 && next == m.begin() && ValidTree(m));

        IntMap c(m);
        CHECK(c.size() == 3 && c[3] == 30 && c[9] == 90 && ValidTree(c));
        c[100] = 1;
        CHECK(m.size() == 3 && m.find(100) == m.end());
        m = c;
        CHECK(m.size() == 4 && m[100] == 1 && ValidTree(m));
        next = m.erase(m.begin(), m.end());
        CHECK(next == m.end() && m.empty() && ValidTree(m));
        m.clear();
        CHECK(m.empty() && ValidTree(m));
    }
    CHECK(t_live() == before);
    {
        /* Many random inserts and erases against a plain table. */
        enum { RANGE = 300 };
        static int have[RANGE], value[RANGE];
        IntMap m;
        unsigned size = 0;
        bool same = true, valid = true;
        for (int step = 0; step < 20000; step++) {
            int key = (int)(Next() % RANGE);
            unsigned what = Next() % 8;
            if (what < 4) {
                int v = (int)Next();
                if (!have[key])
                    size++;
                have[key] = 1;
                value[key] = v;
                m[key] = v;
            } else if (what < 7) {
                unsigned n = m.erase(key);
                if (n != (unsigned)have[key])
                    same = false;
                size -= n;
                have[key] = 0;
            } else {
                IntMap::iterator it = ((IntMapView&)m).Tree().lower_bound(key);
                int k = key;
                while (k < RANGE && !have[k])
                    k++;
                if (k == RANGE ? it != m.end() : (it == m.end() || it->first != k))
                    same = false;
                if (it != m.end()) {
                    IntMap::iterator after = m.erase(it);
                    have[k] = 0;
                    size--;
                    int k2 = k + 1;
                    while (k2 < RANGE && !have[k2])
                        k2++;
                    if (k2 == RANGE ? after != m.end() : (after == m.end() || after->first != k2))
                        same = false;
                }
            }
            if (m.size() != size)
                same = false;
            if (step % 16 == 0 && !ValidTree(m))
                valid = false;
            if (step % 512 == 0) {
                int k = 0;
                for (IntMap::iterator it = m.begin(); it != m.end(); ++it, ++k) {
                    while (k < RANGE && !have[k])
                        k++;
                    if (k == RANGE || it->first != k || it->second != value[k])
                        same = false;
                }
                IntMap copy(m);
                if (!ValidTree(copy) || copy.size() != m.size())
                    valid = false;
            }
        }
        CHECK(same);
        CHECK(valid);
        CHECK(ValidTree(m));

        /* Ascending and descending runs, the worst cases for balance. */
        IntMap up, down;
        for (int k = 0; k < 2000; k++) {
            up[k] = k;
            down[2000 - k] = k;
        }
        CHECK(ValidTree(up) && ValidTree(down) && up.size() == 2000 && down.size() == 2000);
        for (int k = 0; k < 2000; k += 2)
            up.erase(k);
        CHECK(ValidTree(up) && up.size() == 1000 && up.begin()->first == 1);
    }
    CHECK(t_live() == before);
    CHECK(IntTreeView::Refs() == refs);

    /* The shared node goes when the last tree of a type goes. */
    {
        typedef std::map<short, char> Rare;
        struct RareView : Rare::_Imp {
            static bool Gone() { return _Nil == 0 && _Nilrefs == 0; }
        };
        CHECK(RareView::Gone());
        {
            Rare a;
            Rare b;
            a[1] = 2;
            CHECK(!RareView::Gone());
        }
        CHECK(RareView::Gone());
    }
    CHECK(t_live() == before);
    {
        /* The game walks a tree through the address of _Inc. */
        EntryMap m;
        Entry16 e = { { 1, 2, 3, 4 } };
        m[30] = e;
        m[10] = e;
        m[20] = e;
        unsigned sum = 0;
        for (EntryMap::iterator k = m.begin(); k != m.end(); (k.*g_treeInc)())
            sum = sum * 100 + k->first;
        CHECK(sum == 102030);
        std::map<unsigned int, int, std::less<unsigned int> > u;
        u[4000000000u] = 1;
        u[1] = 2;
        CHECK(u.begin()->first == 1);
    }
    CHECK(t_live() == before);
}

/* ---- algorithms ------------------------------------------------------- */

struct Even {
    bool operator()(int x) const { return (x & 1) == 0; }
};

struct Draw {
    int calls;
    int args[16];
    const int* results;
    int operator()(int d)
    {
        args[calls] = d;
        return results[calls++] % d;
    }
};

struct Tagged {
    int key;
    int tag;
};
static bool __stdcall TaggedLess(Tagged a, Tagged b) { return a.key < b.key; }
static bool __stdcall IntLess(int a, int b) { return a < b; }

static void TestAlgorithms()
{
    {
        int a[] = { 1, 2, 3, 4, 5, 6, 7, 8 };
        int* end = std::copy(a + 2, a + 8, a);  /* overlapping, downward */
        const int want[] = { 3, 4, 5, 6, 7, 8, 7, 8 };
        CHECK(end == a + 6);
        for (int i = 0; i < 8; i++)
            CHECK(a[i] == want[i]);
        int b[] = { 1, 2, 3, 4, 5, 6 };
        int* begin = std::copy_backward(b, b + 4, b + 6);  /* overlapping, upward */
        const int wantb[] = { 1, 2, 1, 2, 3, 4 };
        CHECK(begin == b + 2);
        for (int i = 0; i < 6; i++)
            CHECK(b[i] == wantb[i]);
        short s[5] = { 1, 1, 1, 1, 1 };
        std::fill(s + 1, s + 4, (short)0);
        CHECK(s[0] == 1 && s[1] == 0 && s[3] == 0 && s[4] == 1);
        int x = 1, y = 2;
        std::swap(x, y);
        CHECK(x == 2 && y == 1);
        std::iter_swap(&x, &y);
        CHECK(x == 1 && y == 2);
    }
    {
        std::vector<int> v;
        for (int i = 0; i < 6; i++)
            v.push_back(i * 3);
        CHECK(std::find(v.begin(), v.end(), 9) == v.begin() + 3);
        CHECK(std::find(v.begin(), v.end(), 10) == v.end());
        int a[] = { 1, 2, 3, 4, 5, 6 };
        int* end = std::remove_if(a, a + 6, Even());
        const int want[] = { 1, 3, 5, 4, 5, 6 };
        CHECK(end == a + 3);
        for (int i = 0; i < 6; i++)
            CHECK(a[i] == want[i]);
        CHECK(std::remove_if(a, a, Even()) == a);
    }
    {
        /* The element at d trades with the element at draw(d), d = 1, 2, ... */
        const int zeros[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
        Draw draw = { 0, { 0 }, zeros };
        int a[] = { 0, 1, 2, 3 };
        std::random_shuffle(a, a + 4, draw);
        CHECK(draw.calls == 3 && draw.args[0] == 1 && draw.args[1] == 2 && draw.args[2] == 3);
        CHECK(a[0] == 3 && a[1] == 0 && a[2] == 1 && a[3] == 2);
        const int mixed[8] = { 5, 3, 7, 2, 9, 4, 6, 1 };
        Draw draw2 = { 0, { 0 }, mixed };
        int b[] = { 10, 11, 12, 13, 14, 15 };
        std::random_shuffle(b, b + 6, draw2);
        /* By hand: d=1 r=0, d=2 r=1, d=3 r=1, d=4 r=2, d=5 r=4. */
        const int want[] = { 11, 13, 14, 12, 15, 10 };
        for (int i = 0; i < 6; i++)
            CHECK(b[i] == want[i]);
        Draw draw3 = { 0, { 0 }, zeros };
        std::random_shuffle(a, a, draw3);
        std::random_shuffle(a, a + 1, draw3);
        CHECK(draw3.calls == 0);
    }
    {
        /* _Median: the middle key, and for equal keys the same pick as the game's copy. */
        static const int pick[27] = {
            /* a b c in 0..2, c fastest; the argument index returned */
            1, 0, 0, 0, 2, 1, 0, 2, 2,
            1, 2, 0, 1, 1, 0, 0, 0, 2,
            1, 2, 2, 1, 1, 2, 1, 1, 1 };
        bool keys = true, picks = true;
        for (int i = 0; i < 27; i++) {
            Tagged t[3] = { { i / 9, 0 }, { i / 3 % 3, 1 }, { i % 3, 2 } };
            Tagged m = std::_Median(t[0], t[1], t[2], TaggedLess);
            int lo = t[0].key < t[1].key ? t[0].key : t[1].key;
            int hi = t[0].key < t[1].key ? t[1].key : t[0].key;
            int mid = t[2].key < lo ? lo : t[2].key > hi ? hi : t[2].key;
            if (m.key != mid)
                keys = false;
            if (m.tag != pick[i])
                picks = false;
        }
        CHECK(keys);
        CHECK(picks);
        CHECK(std::_SORT_MAX == 16);
    }
    {
        int a[] = { 5, 1, 9, 3, 7, 2, 8 };
        int* split = std::_Unguarded_partition(a, a + 7, 5, IntLess);
        const int want[] = { 2, 1, 3, 9, 7, 5, 8 };
        CHECK(split == a + 3);
        for (int i = 0; i < 7; i++)
            CHECK(a[i] == want[i]);
        int same[] = { 4, 4, 4, 4, 4, 4 };
        split = std::_Unguarded_partition(same, same + 6, 4, IntLess);
        CHECK(split == same + 3);
        CHECK(std::_Val_type(a) == (int*)0);
    }
}

/* ---- string ----------------------------------------------------------- */

static std::string* g_string;
static void __cdecl ErasePastEnd() { g_string->erase(g_string->size() + 1, 1); }

static void TestString()
{
    int before = t_live();
    {
        std::string none;
        CHECK(none.size() == 0 && none.empty() && none.c_str()[0] == 0 && none == "");
        std::string a("units/armcom.fbi");
        CHECK(a.size() == 16 && a == "units/armcom.fbi" && !(a == "units"));
        CHECK(a.c_str()[16] == 0 && a.c_str()[5] == '/');
        CHECK(a.compare("units/armcom.fbj") < 0 && a.compare("units/armcom") > 0 && a.compare("v") < 0);
        std::string b(a);
        CHECK(b == a.c_str() && b.c_str() != a.c_str());
        b.erase(5, 1);
        CHECK(b == "unitsarmcom.fbi" && a == "units/armcom.fbi");
        b.erase(5);
        CHECK(b == "units" && b.size() == 5);
        b.erase();
        CHECK(b.empty() && b == "");
        b = std::string("x");
        b = a;
        a = a;
        CHECK(b == a.c_str() && a.size() == 16);
        a.assign(a, 6, 6);
        CHECK(a == "armcom");
        a.assign(b, 0, 5);
        CHECK(a == "units");
        a.assign(b, 13, 100);
        CHECK(a == "fbi");
        a.assign(a.c_str() + 1);
        CHECK(a == "bi");
        a.assign("");
        CHECK(a.empty() && a.c_str()[0] == 0);
        std::string big("0123456789012345678901234567890123456789012345678901234567890123456789");
        CHECK(big.size() == 70 && big.c_str()[69] == '9' && big.compare(big.c_str()) == 0);
        g_string = &big;
        CHECK(t_catches(ErasePastEnd) == 1);

        /* The harness keeps a vector of names. */
        std::vector<std::string> names;
        names.push_back("a");
        names.push_back("bb");
        names.push_back("ccc");
        names.push_back(names[0]);
        CHECK(names.size() == 4 && names[1] == "bb" && names[3] == "a");
        names.erase(names.begin());
        CHECK(names[0] == "bb" && names[2] == "a" && names[0].size() == 2);
        names.clear();
        CHECK(names.empty());
    }
    CHECK(t_live() == before);
}

extern "C" int __cdecl libcxx5_test(void)
{
    std::_Lockit lock;
    PackedHolder holder;
    holder.after = 1;
    CHECK((char*)&holder.after - (char*)&holder == 61);
    VectorView::Check();
    ListView::Check();
    WideTreeView::Check();
    EntryTreeView::Check();
    TestVector();
    TestList();
    TestMap();
    TestAlgorithms();
    TestString();
    return g_checks;
}
