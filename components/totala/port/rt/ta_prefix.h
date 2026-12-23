/* SPDX-License-Identifier: MIT */
/*
 * Included before every game source file (-include).
 *
 * The game is built without C++ exceptions and without structured exception
 * handling: neither exists for the badge's CPU with this compiler. A guarded
 * block runs its body, and its handlers are dead code. The game throws
 * nothing itself; its handlers were for access violations.
 */
#ifndef TA_PREFIX_H
#define TA_PREFIX_H

#ifdef __cplusplus
#define try if (1)
#define catch(...) else if (0)
#endif

#define __try if (1)
#define __except(...) else if (0)
#define __finally

#endif
