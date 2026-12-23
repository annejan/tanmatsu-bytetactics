/* SPDX-License-Identifier: MIT */
/*
 * The case of src/debug/debug_lib.cpp: the file renames the token
 * _Charalloc before it includes anything, gives a map an allocator of its
 * own with a member of that name, builds the map in place over a struct of
 * its own, and then works on the nodes itself.
 */
#define _Charalloc Allocate

#include <map>
#include <list>
#include <new>

#include "test.h"

static int g_poolCalls;
static unsigned int g_poolBytes;

class PoolAllocator : public std::allocator<int> {
public:
    char* _Charalloc(size_t n)
    {
        ++g_poolCalls;
        g_poolBytes = (unsigned int)n;
        return (char*)t_alloc((unsigned int)n);
    }
};

typedef std::map<unsigned int, int, std::less<unsigned int>, PoolAllocator> PoolMap;

/* The game's own view of the same 16 bytes and of a node. */
struct RawNode {
    RawNode* left;
    RawNode* parent;
    RawNode* right;
    unsigned int key;
    int value;
    int color;
};

struct RawMap {
    char allocator;
    char less;
    RawNode* head;
    bool multi;
    unsigned int count;
};

struct PoolTreeView : PoolMap::_Imp {
    static RawNode* Nil() { return (RawNode*)_Nil; }
};

extern "C" int __cdecl libcxx5_test_rename(void)
{
    static_assert(sizeof(RawMap) == sizeof(PoolMap), "the game's view has the size of the map");
    int start = g_checks;
    RawMap raw;
    PoolMap* m = new (&raw) PoolMap;

    /* The head node and the shared node both came from the pool. */
    CHECK(g_poolCalls == 2 && g_poolBytes == sizeof(RawNode));
    RawNode* nil = PoolTreeView::Nil();
    CHECK(nil != 0 && nil->color == 1 && nil->left == 0 && nil->right == 0);
    CHECK(raw.head != 0 && raw.count == 0 && raw.multi == false);
    CHECK(raw.head->color == 0 && raw.head->parent == nil);
    CHECK(raw.head->left == raw.head && raw.head->right == raw.head);

    (*m)[20] = 2;
    (*m)[10] = 1;
    (*m)[30] = 3;
    CHECK(g_poolCalls == 5 && raw.count == 3);
    RawNode* root = raw.head->parent;
    CHECK(root->key == 20 && root->value == 2 && root->color == 1 && root->parent == raw.head);
    CHECK(raw.head->left == root->left && root->left->key == 10 && root->left->color == 0);
    CHECK(raw.head->right == root->right && root->right->key == 30 && root->right->parent == root);
    CHECK(root->left->left == nil && root->left->right == nil && root->right->right == nil);

    /* A list takes its nodes the same way. */
    std::list<int, PoolAllocator> l;
    l.push_back(1);
    CHECK(g_poolCalls == 7 && g_poolBytes == 12);

    /* The game never destroys this map; free its nodes by hand. */
    l.erase(l.begin(), l.end());
    t_free(root->left);
    t_free(root->right);
    t_free(root);
    t_free(raw.head);
    return g_checks - start;
}
