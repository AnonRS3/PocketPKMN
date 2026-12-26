// PC test of Gen 5 box changes (gameMatchFinish5), bag items (addItemToSave / gameMatchItems),
// B2W2 Memory Link preservation, Hall of Fame flag verification, and gen mismatch / template refusals
// against local BW and B2W2 saves in saves/ (in-memory copies only; source files are never modified).
//
// Exits 0 cleanly with a skip message if saves/ fixtures are not present.
#include "gamematch.hpp"
#include "pkx/PK4.hpp"
#include "pkx/PKX.hpp"
#include "sav/Sav.hpp"
#include "utils/crypto.hpp"
#include "walk_poke.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using Raw = std::vector<u8>;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { printf("  FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static Raw readFile(const char* p)
{
    Raw d;
    FILE* f = fopen(p, "rb");
    if (!f)
        return d;
    fseek(f, 0, SEEK_END);
    d.resize((size_t)ftell(f));
    fseek(f, 0, SEEK_SET);
    if (fread(d.data(), 1, d.size(), f) != d.size())
        d.clear();
    fclose(f);
    return d;
}

static std::unique_ptr<pksm::Sav> openSave(const Raw& r)
{
    std::shared_ptr<u8[]> b(new u8[r.size()]);
    memcpy(b.get(), r.data(), r.size());
    return pksm::Sav::getSave(b, r.size());
}

static bool findOccupiedAndEmpty(const pksm::Sav& sav, int& fb, int& fs, int& tb, int& ts)
{
    fb = fs = tb = ts = -1;
    const int boxes = sav.maxBoxes();
    for (int b = 0; b < boxes && fb < 0; b++)
        for (int s = 0; s < 30 && fb < 0; s++)
            if (sav.pkm((u8)b, (u8)s)->species() != pksm::Species::None)
            {
                fb = b;
                fs = s;
            }
    for (int b = 0; b < boxes && tb < 0; b++)
        for (int s = 0; s < 30 && tb < 0; s++)
            if (b != fb && sav.pkm((u8)b, (u8)s)->species() == pksm::Species::None)
            {
                tb = b;
                ts = s;
            }
    return fb >= 0 && tb >= 0;
}

static void checkMemoryLinkPreserved(const char* label, const Raw& before, const u8* after, bool isB2W2)
{
    if (!isB2W2)
        return;
    // Memory Link blocks live at 0x7E000..0x7EA20; SavB2W2::resign() touches CRCs at 0x7E008, 0x7E408, 0x7E808.
    size_t mlDiff = 0;
    for (u32 i = 0x7E000; i < 0x7EA20 && i < before.size(); i++)
        mlDiff += (after[i] != before[i]);
    printf("   %s: Memory Link bytes changed: %zu\n", label, mlDiff);
    CHECK(mlDiff == 0);
}

static void testBoxAndItems(const char* label, const Raw& before, bool expectB2W2)
{
    printf("=== %s ===\n", label);
    CHECK(before.size() == 0x80000);
    if (before.size() != 0x80000)
        return;

    auto sav = openSave(before);
    CHECK(sav && sav->generation() == pksm::Generation::FIVE && sav->checksumsValid());
    if (!sav || sav->generation() != pksm::Generation::FIVE)
        return;

    const pksm::GameVersion ver = sav->version();
    const bool isB2W2 = (ver == pksm::GameVersion::B2 || ver == pksm::GameVersion::W2);
    CHECK(isB2W2 == expectB2W2);

    std::string why;
    CHECK(walkerbox::gameMatchSupported(*sav, why));

    const u32 len = (u32)before.size();
    const u32 tableChk = isB2W2 ? 0x25FA2u : 0x23F9Au;

    // 1. Box deposit/withdraw via gameMatchFinish5
    int fb = -1, fs = -1, tb = -1, ts = -1;
    if (findOccupiedAndEmpty(*sav, fb, fs, tb, ts))
    {
        auto mon = sav->pkm((u8)fb, (u8)fs);
        std::string note;

        // Place into empty slot in box tb
        sav->pkm(*mon, (u8)tb, (u8)ts, false);
        bool ok1 = walkerbox::gameMatchFinish5(*sav, before.data(), len, tb, note);
        printf("   box commit 1 (box %d): %s - %s\n", tb + 1, ok1 ? "ok" : "REFUSED", note.c_str());
        CHECK(ok1);

        Raw r1(sav->rawData().get(), sav->rawData().get() + len);
        auto check1 = openSave(r1);
        CHECK(check1 && check1->checksumsValid());
        CHECK(check1 && check1->pkm((u8)tb, (u8)ts)->species() == mon->species());

        const u32 bFrom = 0x400u + (u32)tb * 0x1000u;
        const u32 bTo   = bFrom + 0xFF0u;
        const u32 bChk  = bFrom + 0xFF2u;
        const u32 bMir  = (isB2W2 ? 0x25F02u : 0x23F02u) + (u32)tb * 2u;
        size_t outside = 0;
        for (u32 i = 0; i < len; i++)
        {
            bool allowed = (i >= bFrom && i < bTo) || (i >= bChk && i < bChk + 2) ||
                           (i >= bMir && i < bMir + 2) || (i >= tableChk && i < tableChk + 2);
            if (!allowed && r1[i] != before[i])
                outside++;
        }
        printf("   box commit 1: bytes changed outside allowed box/CRC ranges: %zu\n", outside);
        CHECK(outside == 0);
        checkMemoryLinkPreserved(label, before, r1.data(), isB2W2);

        // Empty original slot in box fb
        sav = openSave(r1);
        sav->pkm(*sav->emptyPkm(), (u8)fb, (u8)fs, false);
        bool ok2 = walkerbox::gameMatchFinish5(*sav, r1.data(), len, fb, note);
        printf("   box commit 2 (box %d): %s - %s\n", fb + 1, ok2 ? "ok" : "REFUSED", note.c_str());
        CHECK(ok2);
        Raw r2(sav->rawData().get(), sav->rawData().get() + len);
        auto check2 = openSave(r2);
        CHECK(check2 && check2->checksumsValid());
        CHECK(check2 && check2->pkm((u8)fb, (u8)fs)->species() == pksm::Species::None);
        checkMemoryLinkPreserved(label, r1, r2.data(), isB2W2);

        // Stray edit outside the box must be restored by gameMatchFinish5
        auto straySav = openSave(before);
        const u32 strayOff = 0x19400u + 0x20u; // Trainer1 region
        straySav->pkm(*mon, (u8)tb, (u8)ts, false);
        straySav->rawData().get()[strayOff] ^= 0x01;
        bool strayOk = walkerbox::gameMatchFinish5(*straySav, before.data(), len, tb, note);
        CHECK(strayOk);
        CHECK(straySav->rawData().get()[strayOff] == before[strayOff]);
    }
    else
    {
        printf("   SKIP box move: save has no occupied+empty pair in distinct boxes\n");
    }

    // 2. Bag item delivery via addItemToSave + gameMatchItems
    {
        auto itemSav = openSave(before);
        std::string where, note;
        bool added = walkerbox::addItemToSave(*itemSav, 17, false, where); // Potion
        printf("   addItemToSave(Potion): %s (%s)\n", added ? "ok" : "REFUSED", where.c_str());
        CHECK(added && where == "bag");

        bool itemOk = walkerbox::gameMatchItems(*itemSav, before.data(), len, note);
        printf("   gameMatchItems: %s - %s\n", itemOk ? "ok" : "REFUSED", note.c_str());
        CHECK(itemOk);

        Raw ri(itemSav->rawData().get(), itemSav->rawData().get() + len);
        auto checkI = openSave(ri);
        CHECK(checkI && checkI->checksumsValid());

        const u32 b25Start = 0x18400u;
        const u32 b25End   = b25Start + (isB2W2 ? 0x9ECu : 0x9C0u);
        const u32 b25Chk   = isB2W2 ? 0x18DEEu : 0x18DC2u;
        const u32 b25Mir   = isB2W2 ? 0x25F32u : 0x23F32u;
        size_t outside = 0;
        for (u32 i = 0; i < len; i++)
        {
            bool allowed = (i >= b25Start && i < b25End) || (i >= b25Chk && i < b25Chk + 2) ||
                           (i >= b25Mir && i < b25Mir + 2) || (i >= tableChk && i < tableChk + 2);
            if (!allowed && ri[i] != before[i])
                outside++;
        }
        printf("   item commit: bytes changed outside block 25/CRC ranges: %zu\n", outside);
        CHECK(outside == 0);
        checkMemoryLinkPreserved(label, before, ri.data(), isB2W2);

        // Invalid item ID must be safely refused
        auto badItemSav = openSave(before);
        std::string badWhere;
        CHECK(!walkerbox::addItemToSave(*badItemSav, 9999, false, badWhere));
    }

    // 3. BW vs B2W2 mismatch refusal and corrupted checksum refusal
    {
        auto mismatch = openSave(before);
        std::string note;
        mismatch->version(isB2W2 ? pksm::GameVersion::B : pksm::GameVersion::B2);
        CHECK(!walkerbox::gameMatchFinish5(*mismatch, before.data(), len, 0, note));

        Raw corrupt = before;
        corrupt[0x400] ^= 0xFF; // break box 1 CRC
        auto corSav = openSave(corrupt);
        if (corSav)
            CHECK(!walkerbox::gameMatchFinish5(*corSav, corrupt.data(), len, 0, note));
    }

    // 4. gen != gameGen guard & missing/invalid catch template refusal
    {
        auto guardSav = openSave(before);
        Raw slotBefore = [&] {
            auto p = guardSav->pkm(0, 0);
            auto r = p->rawData();
            return Raw(r.begin(), r.end());
        }();
        auto pk4 = pksm::PKX::getPKM<pksm::Generation::FOUR>(nullptr, pksm::PK4::BOX_LENGTH);
        pk4->species(pksm::Species::Pikachu);
        guardSav->pkm(*pk4, 0, 0, false); // Sav5::pkm ignores non-Generation::FIVE
        auto afterP = guardSav->pkm(0, 0);
        auto afterR = afterP->rawData();
        CHECK(slotBefore.size() == afterR.size() && memcmp(slotBefore.data(), afterR.data(), slotBefore.size()) == 0);

        walkerbox::CatchTemplate badTpl{};
        badTpl.data = nullptr;
        badTpl.gen  = 5;
        walkerbox::CatchTrainer tr{};
        std::unique_ptr<pksm::PKX> outPk;
        std::string catchWhy;
        CHECK(!walkerbox::buildCatch(badTpl, tr, nullptr, false, false, 1, 1, 1, 2026, outPk, catchWhy));

        u8 dummy[16] = {0};
        badTpl.data = dummy;
        badTpl.len  = sizeof(dummy);
        badTpl.gen  = 99;
        CHECK(!walkerbox::buildCatch(badTpl, tr, nullptr, false, false, 1, 1, 1, 2026, outPk, catchWhy));
    }
}

static void testHofPair(const char* label, const Raw& pre, const Raw& post, u32 flagOff, u32 blockChk, u32 mirChk,
                        u32 tblChk)
{
    printf("=== %s Hall of Fame pair ===\n", label);
    CHECK(pre.size() == 0x80000 && post.size() == 0x80000);
    if (pre.size() != 0x80000 || post.size() != 0x80000)
        return;
    CHECK((pre[flagOff] & 0x01) == 0);
    CHECK((post[flagOff] & 0x01) != 0);
    size_t other = 0, total = 0;
    for (u32 i = 0; i < pre.size(); i++)
    {
        if (pre[i] == post[i])
            continue;
        total++;
        bool expected = (i == flagOff) || (i >= blockChk && i < blockChk + 2) || (i >= mirChk && i < mirChk + 2) ||
                        (i >= tblChk && i < tblChk + 2);
        if (!expected)
            other++;
    }
    printf("   HoF flag 0x%05X: 0x%02X -> 0x%02X; diff=%zu (unexpected=%zu)\n", flagOff, pre[flagOff], post[flagOff],
           total, other);
    CHECK(other == 0);
}

int main(int argc, char** argv)
{
    const char* bwPreP   = argc > 1 ? argv[1] : "saves/bw_pre_hof.sav";
    const char* bwPostP  = argc > 2 ? argv[2] : "saves/bw_post_hof.sav";
    const char* bw2PreP  = argc > 3 ? argv[3] : "saves/bw2_pre_hof.sav";
    const char* bw2PostP = argc > 4 ? argv[4] : "saves/bw2_post_hof.sav";

    Raw bwPre = readFile(bwPreP), bwPost = readFile(bwPostP);
    Raw bw2Pre = readFile(bw2PreP), bw2Post = readFile(bw2PostP);
    if (bwPre.empty() || bw2Pre.empty())
    {
        printf("skipped: place Gen 5 save fixtures in saves/ (bw_pre_hof.sav, bw2_pre_hof.sav, etc.)\n");
        return 0;
    }

    testBoxAndItems("BW", bwPre, false);
    testBoxAndItems("B2W2", bw2Pre, true);

    if (!bwPost.empty())
        testHofPair("BW", bwPre, bwPost, 0x204A8u, 0x204EEu, 0x23F5Au, 0x23F9Au);
    if (!bw2Post.empty())
        testHofPair("B2W2", bw2Pre, bw2Post, 0x2038Au, 0x203E2u, 0x25F5Au, 0x25FA2u);

    printf(failures ? "GEN 5 TESTS: %d FAILED\n" : "gen5 tests passed (%d failures)\n", failures);
    return failures != 0;
}
