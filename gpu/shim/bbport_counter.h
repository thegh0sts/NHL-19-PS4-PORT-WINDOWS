// SPDX-License-Identifier: GPL-2.0-or-later
// The frame-rate counter's card (bbport_overlay.cpp): FPS, frame time and its graph, the time of day,
// graphics memory, processor load, and the picture's size from the game to the window. Drawn with
// ImGui's draw list in the launcher's fonts; the sizes are for a 1080p window, `scale` fits others.

#pragma once

#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include "imgui.h"

namespace BbCounter {

struct Fonts {
    ImFont *number, *title, *text; // Barlow Condensed ExtraBold Italic and Bold, Inter SemiBold
};

struct Data {
    float fps = 0, ms = 0;
    const float* history = nullptr; // the last frame times in ms, oldest first
    int history_size = 0;
    const char* clock = "";
    float vram_gb = 0, vram_total_gb = 0; // total 0: unknown
    float cpu = -1;                       // percent of the whole processor; below 0: unknown
    int render_height = 0, output_height = 0;
    const char* scaler = nullptr; // what scales the picture to the window; null: nothing does
    bool scaler_accent = false;   // its tag in the accent colour (FSR), else grey
    float box = 0.8f;             // the box behind it: 0 none, 1 solid; the letters get an edge when it is thin
};

constexpr float Width = 262, Height = 158;

namespace Detail {
constexpr ImU32 White = IM_COL32(255, 255, 255, 255), Soft = IM_COL32(200, 206, 217, 255),
                Dim = IM_COL32(150, 157, 170, 255), Good = IM_COL32(126, 226, 140, 255),
                Warn = IM_COL32(255, 196, 77, 255), Bad = IM_COL32(255, 112, 112, 255),
                Track = IM_COL32(255, 255, 255, 34);

struct Pen {
    ImDrawList* list;
    ImVec2 origin;
    float scale;
    Fonts fonts;
    int edge; // how dark the edge around letters and bars is, 0 to 255: they stay readable on the ice

    ImVec2 At(float x, float y) const {
        return {origin.x + x * scale, origin.y + y * scale};
    }
    float Width(ImFont* font, float size, const char* text) const {
        return font->CalcTextSizeA(size * scale, 9999.0f, 0.0f, text).x / scale;
    }
    // y is the line the letters stand on.
    void Text(ImFont* font, float size, float x, float y, ImU32 colour, const char* text) const {
        const float ascent = font == fonts.text ? 0.80f : 0.833f; // of the size ImGui is given
        const ImVec2 at = At(x, y - ascent * size);
        if (edge > 0) {
            if (colour == Soft || colour == Dim) colour = White; // greys get lost without the box
            const float d = std::max(1.0f, 0.9f * scale);
            const ImU32 dark = IM_COL32(8, 10, 14, edge);
            for (const ImVec2 o : {ImVec2(-d, 0), ImVec2(d, 0), ImVec2(0, -d), ImVec2(0, d), ImVec2(d, d)})
                list->AddText(font, size * scale, ImVec2(at.x + o.x, at.y + o.y), dark, text);
        }
        list->AddText(font, size * scale, at, colour, text);
    }
    void Right(ImFont* font, float size, float x, float y, ImU32 colour, const char* text) const {
        Text(font, size, x - Width(font, size, text), y, colour, text);
    }
    void Bar(float x, float y, float w, float h, ImU32 colour, float round = 0) const {
        if (edge > 0) Box(x - 1, y - 1, w + 2, h + 2, IM_COL32(8, 10, 14, edge), round + 1);
        Box(x, y, w, h, colour, round);
    }
    void Box(float x, float y, float w, float h, ImU32 colour, float round = 0) const {
        list->AddRectFilled(At(x, y), At(x + w, y + h), colour, round * scale);
    }
};

inline const char* Size(int height, char (&text)[16]) {
    if (height == 2160) return "4K";
    std::snprintf(text, sizeof text, "%dp", height);
    return text;
}
} // namespace Detail

inline void Draw(ImDrawList* list, ImVec2 origin, float scale, const Fonts& fonts, ImU32 accent, const Data& v) {
    using namespace Detail;
    const float box = std::clamp(v.box, 0.0f, 1.0f);
    const Pen p{list, origin, scale, fonts, int(std::clamp((0.65f - box) / 0.45f, 0.0f, 1.0f) * 190)};
    constexpr float Left = 15, End = Width - 14;
    char text[32];

    if (box > 0) p.Box(0, 0, Width, Height, IM_COL32(12, 14, 18, int(box * 255)), 8);
    p.Box(0, 13, 4, 27, accent, 2);

    // FPS, frame time, clock
    std::snprintf(text, sizeof text, "%.0f", v.fps);
    p.Text(fonts.number, 38, Left, 38, White, text);
    const float fps_end = Left + std::max(p.Width(fonts.number, 38, text), p.Width(fonts.number, 38, "00"));
    p.Text(fonts.title, 15, fps_end + 6, 38, v.fps >= 57 ? Good : v.fps >= 45 ? Warn : Bad, "FPS");
    std::snprintf(text, sizeof text, "%.1f ms", v.ms);
    p.Text(fonts.text, 13, fps_end + 42, 38, Soft, text);
    p.Right(fonts.text, 13, End, 38, White, v.clock);

    // frame times: the line is 60 FPS (16.7 ms), the top 50 ms
    constexpr float Top = 50, Tall = 26, Most = 50;
    const float line = Top + Tall * (1 - 16.7f / Most), step = v.history_size ? (End - Left) / float(v.history_size) : 0;
    list->AddLine(p.At(Left, line), p.At(End, line), IM_COL32(255, 255, 255, 46), scale);
    for (int i = 0; i < v.history_size; ++i) {
        const float ms = v.history[i], h = std::clamp(ms / Most, 0.04f, 1.0f) * Tall;
        p.Bar(Left + float(i) * step, Top + Tall - h, step * 0.72f, h, ms < 18.5f ? IM_COL32(190, 198, 212, 235) : ms < 25 ? Warn : Bad);
    }

    // graphics memory and processor: a bar and the numbers
    const auto load = [&](float y, const char* name, float part, const char* amount) {
        const ImU32 tone = part >= 0.95f ? Bad : part >= 0.85f ? Warn : White;
        p.Text(fonts.title, 14, Left, y, Dim, name);
        p.Bar(Left + 40, y - 7, 78, 5, Track, 2.5f);
        if (part > 0) p.Box(Left + 40, y - 7, std::max(5.0f, 78 * std::min(part, 1.0f)), 5, part >= 0.85f ? tone : Soft, 2.5f);
        char percent[16] = "-";
        if (part >= 0) std::snprintf(percent, sizeof percent, "%.0f%%", part * 100);
        p.Right(fonts.text, 13, End, y, tone, percent);
        if (amount) p.Right(fonts.text, 13, End - 41, y, tone, amount);
    };
    std::snprintf(text, sizeof text, "%.1f GB", v.vram_gb);
    load(98, "VRAM", v.vram_total_gb > 0 ? v.vram_gb / v.vram_total_gb : -1, text);
    load(119, "CPU", v.cpu < 0 ? -1 : v.cpu / 100, nullptr);

    // the picture: what the game draws, the window it goes to, and what scales it
    if (v.render_height <= 0) return;
    constexpr float Base = 143;
    char size[16];
    float x = Left;
    const char* const render = Size(v.render_height, size);
    p.Text(fonts.text, 13, x, Base, White, render);
    x += p.Width(fonts.text, 13, render);
    if (v.output_height <= 0 || v.render_height == v.output_height) {
        p.Text(fonts.text, 13, x + 6, Base, Dim, "native");
        return;
    }
    const float middle = Base - 4.5f;
    const ImVec2 head[] = {p.At(x + 15, middle - 4), p.At(x + 19.5f, middle), p.At(x + 15, middle + 4)};
    const auto arrow = [&](ImU32 colour, float more) {
        list->AddLine(p.At(x + 8 - more, middle), p.At(x + 19, middle), colour, (1.6f + 2 * more) * scale);
        list->AddPolyline(head, 3, colour, 0, (1.6f + 2 * more) * scale);
    };
    if (p.edge > 0) arrow(IM_COL32(8, 10, 14, p.edge), 0.9f);
    arrow(p.edge > 0 ? White : Soft, 0);
    x += 27;
    const char* const output = Size(v.output_height, size);
    p.Text(fonts.text, 13, x, Base, White, output);
    x += p.Width(fonts.text, 13, output);
    if (!v.scaler) return;
    const float w = p.Width(fonts.title, 13, v.scaler);
    x = End - w - 15;
    const ImVec2 plate[] = {p.At(x + 4, middle - 8), p.At(x + w + 15, middle - 8), p.At(x + w + 11, middle + 8), p.At(x, middle + 8)};
    list->AddConvexPolyFilled(plate, 4, v.scaler_accent ? accent : IM_COL32(74, 80, 92, 255));
    const ImVec4 plate_colour = ImGui::ColorConvertU32ToFloat4(accent);
    const bool light = v.scaler_accent && plate_colour.x * 0.30f + plate_colour.y * 0.59f + plate_colour.z * 0.11f > 0.5f;
    Pen letters = p;
    letters.edge = 0; // they have the plate behind them
    letters.Text(fonts.title, 13, x + 7.5f, Base - 0.3f, light ? IM_COL32(16, 32, 63, 255) : White, v.scaler);
}

} // namespace BbCounter
