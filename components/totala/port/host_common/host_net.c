/* SPDX-License-Identifier: MIT */
/*
 * The network of a machine that has no DirectPlay.
 *
 * Every function answers as the Windows implementation does when the
 * interface could not be created: no connection, no providers, no sessions.
 * Single-player never gets further than that, and the multiplayer menus
 * show their own "no connection" texts.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "host.h"
#include "ta_port.h"

/* Results of the kind DirectPlay gives. */
#define NET_OK 0
#define NET_GENERIC ((int)0x80004005)
#define NET_NO_CONNECTION ((int)0x887700aa)
#define NET_UNAVAILABLE ((int)0x887700fa)
#define NET_UNINITIALIZED ((int)0x88770140)

/*
 * The session record lies inside the game's state block, so its layout is
 * the game's. Pointers are 32-bit numbers here; only the fields this file
 * writes have names.
 */
struct host_net {
    char name[0x10];
    char unused_10[0x431 - 0x10];
    uint32_t guids;
    uint32_t conns;
    uint32_t names;
    struct host_guid application;
    struct host_guid sp;
    uint32_t desc_size;
    uint32_t desc_flags;
    char desc_rest[0x50 - 8];
    int32_t hwnd;
    char unused_4b1[4];
    uint32_t from;
    uint32_t to;
    uint32_t games;
    uint32_t dp1;
    uint32_t dp;
    uint32_t created;
    uint32_t lobby;
    uint32_t connection;
    int32_t connection_size;
    char compression_off[4];
    int32_t max_players;
    int32_t enum_timeout;
    int32_t provider_count;
    int32_t count;
} __attribute__((packed));

_Static_assert(offsetof(struct host_net, guids) == 0x431, "host_net layout");
_Static_assert(offsetof(struct host_net, application) == 0x43d, "host_net layout");
_Static_assert(offsetof(struct host_net, desc_size) == 0x45d, "host_net layout");
_Static_assert(offsetof(struct host_net, hwnd) == 0x4ad, "host_net layout");
_Static_assert(offsetof(struct host_net, dp1) == 0x4c1, "host_net layout");
_Static_assert(offsetof(struct host_net, connection) == 0x4d1, "host_net layout");
_Static_assert(offsetof(struct host_net, max_players) == 0x4dd, "host_net layout");
_Static_assert(sizeof(struct host_net) == 0x4ed, "host_net layout");

struct host_net_pair {
    uint32_t dp;
    uint32_t dp3;
};

static int g_guarantee = 1;
static int g_enum_result;

static void no_interfaces(struct host_net *net)
{
    net->created = 0;
    net->lobby = 0;
    net->connection = 0;
    net->connection_size = 0;
}

/* ---- texts and switches ---- */

const char *host_net_error_string(int error)
{
    /* Only the results this file can give have a text of their own. */
    switch (error) {
    case NET_OK:
        return "DP_OK - The request completed successfully.";
    case NET_GENERIC:
        return "DPERR_GENERIC - An undefined error condition occurred. ";
    case NET_NO_CONNECTION:
        return "DPERR_NOCONNECTION - No communication link was established. ";
    case NET_UNAVAILABLE:
        return "DPERR_UNAVAILABLE - The requested service provider or session is not available. ";
    case NET_UNINITIALIZED:
        return "DPERR_UNINITIALIZED - An object was not initialized. ";
    }
    return "DPERR_IHAVENOBLOODYIDEA - DirectPlay returned an undocumented return value.";
}

int host_net_enum_sessions_result(void)
{
    return g_enum_result;
}

/* This host hands no block to the game. */
void host_net_free(void *block)
{
    (void)block;
}

int host_net_guarantee_packets(int enable)
{
    int before = g_guarantee;

    g_guarantee = enable;
    return before;
}

/* ---- the session ---- */

int host_net_send_packet(struct host_net *net, unsigned from, unsigned to, void *data, unsigned size)
{
    (void)net;
    (void)from;
    (void)to;
    (void)data;
    (void)size;
    return NET_NO_CONNECTION;
}

int host_net_receive_packet(struct host_net *net, void *data, unsigned *size)
{
    (void)net;
    (void)data;
    (void)size;
    return NET_NO_CONNECTION;
}

int host_net_update_game_info(struct host_net *net, char *name, char *data, int user1, int user2, int user3,
                              int user4)
{
    (void)net;
    (void)name;
    (void)data;
    (void)user1;
    (void)user2;
    (void)user3;
    (void)user4;
    return 0;
}

int host_net_create_new_game(struct host_net *net, char *name, char *password, int user1, int user2, int user3,
                             int user4)
{
    (void)net;
    (void)name;
    (void)password;
    (void)user1;
    (void)user2;
    (void)user3;
    (void)user4;
    return 0;
}

int host_net_create_or_join_lobby_game(struct host_net *net, char *password, unsigned max_players, unsigned user1,
                                       unsigned user2, unsigned user3, unsigned user4)
{
    (void)net;
    (void)password;
    (void)max_players;
    (void)user1;
    (void)user2;
    (void)user3;
    (void)user4;
    return 0;
}

/* The handles were never ours to release: clear them. */
void host_net_uninit(struct host_net *net)
{
    net->dp = 0;
    net->dp1 = 0;
    no_interfaces(net);
}

void host_net_init_defaults(struct host_net *net)
{
    net->max_players = 0x10;
    net->enum_timeout = 0x5dc;
}

int host_net_get_games(struct host_net *net, void *sessions, int (*poll)(void))
{
    (void)sessions;
    (void)poll;
    net->count = 0;
    return -1;
}

int host_net_quit_game(struct host_net *net)
{
    (void)net;
    return 1;
}

int host_net_join_game(struct host_net *net, const struct host_guid *guid)
{
    (void)net;
    (void)guid;
    return 0;
}

/* The first call tries to create the interface, which fails here. */
int host_net_get_connections(struct host_net *net, void *guids, void *conns, void *names,
                             const struct host_guid *application)
{
    (void)guids;
    (void)conns;
    (void)names;
    g_guarantee = 0;
    if (application != NULL)
        net->application = *application;
    no_interfaces(net);
    net->dp1 = 0;
    net->dp = 0;
    memset(&net->sp, 0, sizeof net->sp);
    return 0;
}

unsigned int host_net_password_required(struct host_net *net)
{
    return net->desc_flags & 0x400;
}

int host_net_init_lobbied_connection(struct host_net *net)
{
    if (net->lobby != 0)
        return 0;
    no_interfaces(net);
    return 0;
}

int host_net_init_connection(struct host_net *net, int *connection)
{
    (void)net;
    (void)connection;
    return 0;
}

/* ---- players and addresses ---- */

int host_net_add_player(struct host_net *net, unsigned *id, char *short_name, char *long_name, char *name,
                        short version_major, short version_minor)
{
    (void)net;
    (void)id;
    (void)short_name;
    (void)long_name;
    (void)name;
    (void)version_major;
    (void)version_minor;
    return 0;
}

int host_net_remove_player(struct host_net *net, unsigned id)
{
    (void)net;
    (void)id;
    return 0;
}

int host_net_get_player_name(struct host_net *net, unsigned id, void *data, unsigned *size)
{
    (void)net;
    (void)id;
    (void)data;
    (void)size;
    return NET_UNINITIALIZED;
}

int host_net_set_player_name(struct host_net *net, unsigned id, void *name, unsigned flags)
{
    (void)net;
    (void)id;
    (void)name;
    (void)flags;
    return NET_UNINITIALIZED;
}

int host_net_enum_players(struct host_net *net, void *session, void *callback, void *context, unsigned flags)
{
    (void)net;
    (void)session;
    (void)callback;
    (void)context;
    (void)flags;
    return NET_UNINITIALIZED;
}

int host_net_create_compound_address(struct host_net *net, void *elements, unsigned count, void *address,
                                     unsigned *size)
{
    (void)net;
    (void)elements;
    (void)count;
    (void)address;
    (void)size;
    return NET_UNINITIALIZED;
}

int host_net_enum_address(struct host_net *net, void *callback, void *address, unsigned size, void *context)
{
    (void)net;
    (void)callback;
    (void)address;
    (void)size;
    (void)context;
    return NET_UNINITIALIZED;
}

int host_net_create_play_interface(const struct host_guid *provider, struct host_net_pair *pair)
{
    (void)provider;
    memset(pair, 0, sizeof *pair);
    return NET_UNAVAILABLE;
}

int host_net_release_play_interface(struct host_net_pair *pair)
{
    pair->dp3 = 0;
    pair->dp = 0;
    return 0;
}

int host_net_get_player_address(struct host_net_pair *pair, unsigned player, void *data, unsigned *size)
{
    (void)pair;
    (void)player;
    (void)data;
    (void)size;
    return NET_UNINITIALIZED;
}

/* ---- the lobby and Cavedog's online service ---- */

int host_net_register_application(const char *name, const char *file, const char *command_line, const char *folder)
{
    (void)name;
    (void)file;
    (void)command_line;
    (void)folder;
    return 0;
}

int host_net_online_button(int button, char *message, unsigned int size, void *translate)
{
    (void)button;
    (void)message;
    (void)size;
    (void)translate;
    return 2;
}

unsigned int host_net_online_link_info(void *links)
{
    (void)links;
    return 0;
}

int host_net_online_load_config(char *file, void *config, int size)
{
    (void)file;
    (void)config;
    (void)size;
    return 0;
}

void host_net_online_unload(void)
{
}
