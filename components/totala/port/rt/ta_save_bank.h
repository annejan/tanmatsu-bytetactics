/* SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived */
/*
 * Saves a match one account at a time.
 *
 * A saved game is a bank of accounts: Units, Mapping, Metal and so on. The game
 * makes all of them in the heap, then writes the file, and only then frees
 * them: 1.1 MB for 143 units, and 0.8 MB more to pack the largest account. In a
 * big battle the badge does not have that, and the save was refused.
 *
 * SaveGameFile() calls ta_save_begin() first. From then on an account goes to
 * the file, and its memory back to the heap, when the game opens the next one.
 * Small accounts wait for a large one or for the end, so the accounts are in
 * the file in the order of the original, and the file is the same byte for byte.
 * If the game opens an account again that is in the file already, a second one
 * with the same name follows; the loader puts the two together.
 *
 * The file has another name until it is whole. Then it replaces the saved game
 * of that name. So a full card, a card error or the power button leaves the
 * older saved game as it was, and SaveGameFile() tells whether it worked.
 *
 * Included by files/hapi_bank.cpp (edits in tools/host/overlay.py), because it
 * needs the structures of that file.
 */
#ifndef TA_SAVE_BANK_H
#define TA_SAVE_BANK_H

/* port/host_common/ta_path.c. Returns 1 when `to` is now what `from` was. */
extern "C" int __cdecl ta_file_replace(const char* from, const char* to);

namespace {

const int kAccountToWrite = 64 << 10; /* bytes that are worth a write */

struct SaveInParts {
    AccountBank* bank; /* 0: no save is being made */
    void* file;
    int written; /* accounts of the bank that are in the file */
    bool failed;
    StringPool pool;
    BankFileHeader header;
    char part[264]; /* the file's name until it is whole */
} s_save;

/* Notes a write that did not work: the game does not look at it. */
unsigned int SaveWrite(void* file, const void* data, unsigned int size)
{
    unsigned int done = host_file_write(file, data, size);
    if (done != size)
        s_save.failed = true;
    return done;
}

int AccountBytes(const BankAccount* account)
{
    int bytes = 0;
    for (int i = 0; i < account->boxCount; i++)
        bytes += account->boxes[i].size;
    return bytes;
}

void WriteAccounts(AccountBank* bank)
{
    for (; s_save.written < bank->bank->count; s_save.written++)
        bank->SaveAccount(s_save.written, s_save.file, &s_save.pool, 1);
}

/*
 * An account that is in the file is not needed in the heap any more. All of it
 * goes, also its thousand small names, before a buffer is taken to pack it: the
 * heap must have that in one piece. The list of names moves out of the way too.
 */
void AccountWritten(AccountBank* bank, BankAccount* account, StringPool* pool)
{
    if (s_save.bank != bank)
        return;
    for (int i = 0; i < account->boxCount; i++) {
        if (account->boxes[i].named != 0)
            GameFreeThunk(account->boxes[i].name);
        if (account->boxes[i].data != 0)
            GameFreeThunk(account->boxes[i].data);
    }
    for (int i = 0; i < account->itemCount; i++) {
        GameFreeThunk(account->items[i].name);
        if (account->items[i].type == 3)
            GameFreeThunk(account->items[i].string);
    }
    if (account->boxes != 0)
        GameFreeThunk(account->boxes);
    if (account->items != 0)
        GameFreeThunk(account->items);
    account->boxes = 0;
    account->items = 0;
    account->boxCount = 0;
    account->itemCount = 0;

    int handler = SetOutOfMemoryHandler(0);
    char* names = (char*)GameAllocShared(pool->len);
    SetOutOfMemoryHandler(handler);
    if (names != 0) {
        memcpy(names, pool->data, pool->len);
        GameFreeThunk(pool->data);
        pool->data = names;
    }
}

/* The first account that OpenAccount() may find. Writes the accounts before the new one, when they are large. */
int FirstAccount(AccountBank* bank, const char* name)
{
    if (s_save.bank != bank)
        return 0;
    AccountList* list = bank->bank;
    if (list->current >= 0 && _strcmpi(list->accounts[list->current].name, name) != 0) {
        int bytes = 0;
        for (int i = s_save.written; i < list->count; i++)
            bytes += AccountBytes(&list->accounts[i]);
        if (bytes >= kAccountToWrite)
            WriteAccounts(bank);
    }
    return s_save.written;
}

}

/*
 * Makes the current box `size` bytes large and returns its bytes, for the maker
 * to fill in. The game makes a copy of its own first: 400 KB on a large map.
 */
unsigned char* __cdecl ta_save_box(void* bank, int size)
{
    AccountList* list = ((AccountBank*)bank)->bank;
    BankAccount* account = &list->accounts[list->current];
    SafeDepositBox* box = &account->boxes[account->currentBox];
    box->data = (char*)GameReallocIgnoreTag((int*)box->data, size);
    box->size = size;
    box->pos = size;
    return (unsigned char*)box->data;
}

/*
 * `bank` is new and empty. Returns 0 when the file cannot be made: then the
 * accounts must not be made either, because all of them would stay in the heap.
 * Every ta_save_begin() that returns 1 needs a ta_save_end().
 */
int __cdecl ta_save_begin(void* bank, const char* path, const char* name)
{
    memset(&s_save, 0, sizeof s_save);
    if (strlen(path) >= sizeof s_save.part - 10)
        return 0;
    strcpy(s_save.part, path);
    char* folder = strrchr(s_save.part, '\\');
    strcpy(folder != 0 ? folder + 1 : s_save.part, "saving.tmp");
    s_save.file = host_file_create(s_save.part, 0);
    if (s_save.file == 0) {
        host_log("save: the file could not be made\n");
        return 0;
    }
    strncpy(s_save.header.magic, "HAPIBANK", 8);
    s_save.header.version = 1;
    s_save.header.headerSize = sizeof(BankFileHeader);
    s_save.pool.len = strlen(name) + 1;
    s_save.pool.data = (char*)GameReallocIgnoreTag(0, s_save.pool.len);
    strcpy(s_save.pool.data, name);
    SaveWrite(s_save.file, &s_save.header, sizeof(BankFileHeader));
    s_save.bank = (AccountBank*)bank;
    return 1;
}

/* Returns 1 when the match is saved in `path`. */
int __cdecl ta_save_end(void* bank, const char* path)
{
    WriteAccounts((AccountBank*)bank);
    s_save.bank = 0;

    /* The names, as SaveBank() writes them. */
    void* file = s_save.file;
    StringPool* pool = &s_save.pool;
    host_file_seek(file, 0, HOST_SEEK_END);
    s_save.header.poolOffset = host_file_seek(file, 0, HOST_SEEK_CUR);
    pool->csize = SquashMaxPackedSize(pool->len, 2);
    int handler = SetOutOfMemoryHandler(0);
    char* packed = (char*)GameAllocShared(pool->csize);
    SetOutOfMemoryHandler(handler);
    if (packed != 0 && SquashPack((SquashChunkHeader*)packed, &pool->csize, pool->data, pool->len, 1, 0) == 0
        && pool->csize < pool->len) {
        SaveWrite(file, packed, pool->csize);
        s_save.header.compressed = true;
    } else {
        SaveWrite(file, pool->data, pool->len);
    }
    int size = host_file_seek(file, 0, HOST_SEEK_CUR);
    if (host_file_seek(file, 0, HOST_SEEK_SET) != 0)
        s_save.failed = true;
    SaveWrite(file, &s_save.header, sizeof(BankFileHeader));
    host_file_close(file);
    if (packed != 0)
        GameFreeThunk(packed);
    GameFreeThunk(pool->data);

    /* What the card has now: the end of the file goes there when it is closed. */
    char magic[8];
    file = host_file_open_read(s_save.part);
    if (file == 0 || host_file_size(file) != size || host_file_read(file, magic, 8) != 8
        || memcmp(magic, "HAPIBANK", 8) != 0)
        s_save.failed = true;
    if (file != 0)
        host_file_close(file);
    if (s_save.failed) {
        host_log("save: the file could not be written\n");
        RemoveFile(s_save.part); /* on a full card it has all the room that was left */
        return 0;
    }
    /* When this fails the file stays: it can be the only copy. */
    return ta_file_replace(s_save.part, path);
}

#endif
