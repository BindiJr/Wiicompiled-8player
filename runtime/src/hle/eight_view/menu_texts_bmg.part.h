// Part of eight_view_menu.cpp: custom texts: the BMG lookups.
// Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_menu.cpp above the includes.

// ---- Custom texts: the BMG lookups (called first by eight_view_mode.cpp's hooks) ----------------
// BMGHolder::GetMsgId(holder, id) -> index.
bool EightViewMenuGetMsgId(CpuContext* ctx) {
    const uint32_t message = ctx->gpr[4];
    const bool positive = message >= kCustomMessageBase + kPositiveIdFlag;
    const uint32_t plain = positive ? message - kPositiveIdFlag : message;
    if (plain < kCustomMessageBase || plain >= kCustomMessageBase + g_customCount) {
        return false;
    }
    const uint32_t k = plain - kCustomMessageBase;
    ctx->gpr[4] = g_customTexts[k].styleMessage;
    MKW_GUEST_NEXT(805F8C88)(ctx);
    const int32_t index = static_cast<int32_t>(ctx->gpr[3]);
    static uint32_t s_logged = 0;
    if (s_logged < 4) {
        ++s_logged;
        RT_LOGF("eight-view", "menu: custom text %u looked up (style index %d)%c", k, index, 10);
    }
    ctx->gpr[3] = index < 0 ? 0xFFFFFFFFu
                            : (positive ? kPositiveIndexTag : kCustomIndexTag) | (static_cast<uint32_t>(index) << 8) | k;
    return true;
}

bool IsCustomIndex(uint32_t index) {
    return (index & 0xC0000000u) == kCustomIndexTag || (index & 0xF0000000u) == kPositiveIndexTag;
}

// BMGHolder::GetMessageById(holder, index) -> UTF-16 text.
bool EightViewMenuGetMessageById(CpuContext* ctx) {
    const uint32_t index = ctx->gpr[4];
    if (!IsCustomIndex(index)) {
        return false;
    }
    const uint32_t k = index & 0xFFu;
    if (g_customBuffer == 0) {
        const CpuContext saved = *ctx;
        MKW_GUEST_FUNC(80008E84)(ctx); // RKSystem::GetStaticInstance
        const uint32_t heap = Memory::Read32(ctx->gpr[3] + 100); // system heap
        ctx->gpr[3] = kCustomSlots * kCustomSlotBytes;
        ctx->gpr[4] = 4;
        ctx->gpr[5] = heap;
        MKW_GUEST_FUNC(80229814)(ctx); // EGG::Heap::Alloc
        g_customBuffer = IsGuestPointer(ctx->gpr[3]) ? ctx->gpr[3] : 0;
        *ctx = saved;
    }
    if (g_customBuffer == 0 || k >= g_customCount) {
        ctx->gpr[4] = (index & kCustomStyleMask) >> 8;
        MKW_GUEST_NEXT(805F8CF0)(ctx);
        return true;
    }
    const uint32_t out = g_customBuffer + k * kCustomSlotBytes;
    const auto& text = g_customTexts[k].text;
    uint32_t i = 0;
    for (; text[i] != 0 && i < kCustomSlotBytes / 2 - 1 && i + 1 < text.size(); ++i) {
        Memory::Write16(out + i * 2, text[i]);
    }
    Memory::Write16(out + i * 2, 0);
    ctx->gpr[3] = out;
    return true;
}

// BMGHolder::GetFontIndex(holder, index): the style message's.
bool EightViewMenuGetFontIndex(CpuContext* ctx) {
    const uint32_t index = ctx->gpr[4];
    if (!IsCustomIndex(index)) {
        return false;
    }
    ctx->gpr[4] = (index & kCustomStyleMask) >> 8;
    MKW_GUEST_NEXT(805F8D2C)(ctx);
    return true;
}

