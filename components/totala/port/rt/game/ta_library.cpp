// SPDX-License-Identifier: MIT
//
// Library functions that the game reaches under Windows or zlib 1.0.4 names
// with the __stdcall convention. Compiled on the game side: the declarations
// here give the spelling the game's objects ask for.

extern "C" int __cdecl ta_zlib_compress(unsigned char*, unsigned long*, const unsigned char*, unsigned long);
extern "C" int __cdecl ta_zlib_uncompress(unsigned char*, unsigned long*, const unsigned char*, unsigned long);

void __stdcall _compress(char* out, int* outSize, char* in, int size)
{
    ta_zlib_compress((unsigned char*)out, (unsigned long*)outSize, (const unsigned char*)in, size);
}

int __stdcall _uncompress(unsigned char* out, unsigned long* outSize, unsigned char* in, unsigned long size)
{
    return ta_zlib_uncompress(out, outSize, in, size);
}

// Copies at most size - 1 characters and always ends the string.
extern "C" char* __stdcall lstrcpynA(char* out, const char* in, int size)
{
    if (size <= 0)
        return out;
    char* p = out;
    while (--size > 0 && *in != '\0')
        *p++ = *in++;
    *p = '\0';
    return out;
}
