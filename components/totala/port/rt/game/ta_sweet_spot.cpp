// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
//
// Where a weapon aims at a unit: the middle of the piece that the target's
// script names ("SweetSpot"), as it stands now.
//
// The original turns every point of every piece of the target for each such
// question and then reads the points of one piece. In a battle that was half of
// a step. Only the turns of that piece and of the pieces that carry it change
// its points, so only those are made here, on a copy of its points. The model
// itself is posed when somebody reads it: UpdateObjectState().
//
// ModelState::animDirty says what is known:
//   0  the points are posed for state->pos
//   1  something changed. Every writer of a piece's place or angle puts a 1.
//   2  the points are not posed, but the answer below is right for state->pos
//   3  both are right
// The overlay (tools/host/overlay.py) gives GetSweetSpot() and
// UpdateObjectState() these meanings. A new model starts with 1, so an answer
// of an earlier unit in the same slot is never used.
//
// TA_CHECK_POSE=1 (overlay.py) compares each answer with the original way, and
// the points of each model that was posed later with those the original had. It
// spoils the points of a model that is not posed.
// Compiled on the game side.

#include <string.h>

#include "../../interfaces/host.h"
#include "scripts/object_state.h"
#include "graphics/model_types.h"
#include "util/vec3.h"

extern "C" void __cdecl ta_turn_box(const short* angles, const int* deltas, int depth, const int* points, int count, int* box);

namespace {

enum { DEEPEST = 8, ANSWERS = 512 };

// The last answer for a unit, from the unit's own place. 8 KB in PSRAM.
struct Answer {
    unsigned short unit;
    short piece;
    Vec3 middle;
};

Answer s_answers[ANSWERS];

// The middle of the points and the piece's origin, as GetPieceCenter() has it.
void Middle(const int* box, Vec3* out)
{
    out->x = (box[3] + box[0]) / 2;
    out->y = (box[4] + box[1]) / 2;
    out->z = (box[5] + box[2]) / 2;
}

// 0: the piece is not below the model's root, or too deep.
int Calculate(const ModelState* state, const ModelPiece* piece, Vec3* out)
{
    Vector3s angles[DEEPEST];
    Vec3 deltas[DEEPEST];
    int box[6], depth = 0;
    const ModelPiece* const root = state->root;
    const Object3do* own = PIECE_OBJECT(piece);

    // The same angles and distances as in PoseModel().
    for (const ModelPiece* p = piece; ; p = p->parent) {
        if (p == nullptr || depth == DEEPEST)
            return 0;
        const Object3do* object = PIECE_OBJECT(p);
        angles[depth].x = p->short_14;
        angles[depth].y = p->short_12;
        angles[depth].z = p->short_10;
        deltas[depth].x = p->rot_x + object->box_x;
        deltas[depth].y = p->rot_y + object->box_y;
        deltas[depth].z = p->rot_z + object->box_z;
        depth++;
        if (p == root)
            break;
    }
    angles[depth - 1].x += state->pos.x;
    angles[depth - 1].y += state->pos.y;
    angles[depth - 1].z += state->pos.z;
    ta_turn_box(&angles[0].x, &deltas[0].x, depth, (const int*)own->vertices, own->vertexCount, box);
    Middle(box, out);
    return 1;
}

}

#ifdef TA_CHECK_POSE
#include <stdio.h>

static unsigned int s_wanted[65536];
static unsigned int s_asked, s_kept, s_posed;

static unsigned int PointsHash(const ModelState* state)
{
    unsigned int hash = 2166136261u;
    for (int i = 0; i < state->count; i++) {
        const ModelPiece* piece = &state->pieces[i];
        const int* v = (const int*)piece->points.get();
        for (int n = PIECE_OBJECT(piece)->vertexCount * 3; n > 0; n--)
            hash = (hash ^ (unsigned int)*v++) * 16777619u;
        hash = (hash ^ (unsigned int)piece->offset.x ^ (unsigned int)piece->offset.y * 31u ^ (unsigned int)piece->offset.z * 977u) * 16777619u;
    }
    return hash;
}

static void SpoilPoints(ModelState* state)
{
    const int kFar = 291 << 16;
    for (int i = 0; i < state->count; i++) {
        ModelPiece* piece = &state->pieces[i];
        int* v = (int*)piece->points.get();
        for (int n = PIECE_OBJECT(piece)->vertexCount * 3; n > 0; n--)
            *v++ = kFar;
        piece->offset.x = piece->offset.y = piece->offset.z = kFar;
    }
}

// After the model of `unit` was posed later than the original does it.
void __cdecl ta_pose_check(UnitDrawView* unit)
{
    if (PointsHash(unit->state) != s_wanted[unit->id])
        host_fatal(0, "ta_sweet_spot", "a model that was posed later differs");
    s_posed++;
}
#endif

// The middle of `piece` from the unit's place. 0: ask the original way.
int __stdcall ta_sweet_spot(UnitDrawView* unit, int index, Vec3* out)
{
    ModelState* state = unit->state;
    if (state == nullptr || index < 0 || index >= state->count)
        return 0;

    Answer* answer = &s_answers[unit->id % ANSWERS];
    int known = state->animDirty;
    if (memcmp(&state->pos, &unit->angles, sizeof state->pos) != 0)
        known = 1;
    if ((known & 2) == 0 || answer->unit != unit->id || answer->piece != index) {
        const ModelPiece* piece = &state->pieces[index];
        Vec3 middle;
        state->pos = unit->angles;
        if (!Calculate(state, piece, &middle))
            return 0;
        answer->unit = unit->id;
        answer->piece = (short)index;
        answer->middle = middle;
        state->animDirty = known == 0 || known == 3 ? 3 : 2;
    }
#ifdef TA_CHECK_POSE
    else
        s_kept++;
    // The original, for the comparison.
    unsigned int before = PointsHash(state);
    RestorePieceVertices(state->root, 0);
    PoseModel(state, state->root, 0);
    s_wanted[unit->id] = PointsHash(state);
    if (state->animDirty == 3 && s_wanted[unit->id] != before)
        host_fatal(0, "ta_sweet_spot", "a posed model has other points");
    int box[6] = { 0, 0, 0, 0, 0, 0 };
    const int* v = (const int*)state->pieces[index].points.get();
    for (int n = PIECE_OBJECT(&state->pieces[index])->vertexCount; n > 0; n--)
        for (int i = 0; i < 3; i++, v++) {
            if (*v < box[i])
                box[i] = *v;
            if (*v > box[i + 3])
                box[i + 3] = *v;
        }
    Vec3 want;
    Middle(box, &want);
    if (memcmp(&want, &answer->middle, sizeof want) != 0)
        host_fatal(0, "ta_sweet_spot", "the answer differs");
    // Here the normal build has old points in the model. Points far away show a
    // reader that does not pose the model first, in the match or in a picture.
    if (state->animDirty == 2)
        SpoilPoints(state);
    if (++s_asked % 10000 == 0) {
        char line[120];
        sprintf(line, "sweet spots: %u asked, %u kept, %u models posed later, all the same\n", s_asked, s_kept, s_posed);
        host_log(line);
    }
#endif
    out->x = answer->middle.x;
    out->y = answer->middle.y;
    out->z = answer->middle.z;
    return 1;
}
