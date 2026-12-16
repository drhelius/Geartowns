/*
 * Geartowns - FM Towns Emulator
 * Copyright (C) 2026  Ignacio Sanchez

 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see http://www.gnu.org/licenses/
 *
 */

#define GUI_DEBUG_AUDIO_IMPORT
#include "gui_debug_audio.h"

#include <math.h>
#include "imgui.h"
#include "implot.h"
#include "fonts/IconsMaterialDesign.h"
#include "geartowns.h"
#include "audio/audio.h"
#include "cdrom/cdrom_audio.h"
#include "cdrom/cdrom_media.h"
#include "../config.h"
#include "../emu.h"
#include "../gui.h"
#include "../gui_colors.h"
#include "../utils.h"
#include "gui_debug_constants.h"
#include "gui_debug_memory.h"
#include "gui_debug_widgets.h"

static const double k_ym3438_sample_rate = (double)GT_SOUND_CLOCK_RATE / k_ym3438_native_sample_cycles;
static const double k_rf5c68_sample_rate = (double)GT_SOUND_CLOCK_RATE / k_rf5c68_cycles_per_sample;
static const float k_scope_samples_per_pixel = 2.5f;

struct AlgorithmLayout
{
    s8 x[4];
    s8 y[4];
    u8 links[4][2];
    int link_count;
    u8 carriers;
};

static const AlgorithmLayout k_algorithm_layouts[8] =
{
    { { 0, 1, 2, 3 }, { 0, 0, 0, 0 }, { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 0, 0 } }, 3, 0x08 },
    { { 0, 0, 1, 2 }, { 0, 1, 0, 0 }, { { 0, 2 }, { 1, 2 }, { 2, 3 }, { 0, 0 } }, 3, 0x08 },
    { { 1, 0, 1, 2 }, { 0, 1, 1, 0 }, { { 0, 3 }, { 1, 2 }, { 2, 3 }, { 0, 0 } }, 3, 0x08 },
    { { 0, 1, 1, 2 }, { 0, 0, 1, 0 }, { { 0, 1 }, { 1, 3 }, { 2, 3 }, { 0, 0 } }, 3, 0x08 },
    { { 0, 1, 0, 1 }, { 0, 0, 1, 1 }, { { 0, 1 }, { 2, 3 }, { 0, 0 }, { 0, 0 } }, 2, 0x0A },
    { { 0, 1, 1, 1 }, { 1, 0, 1, 2 }, { { 0, 1 }, { 0, 2 }, { 0, 3 }, { 0, 0 } }, 3, 0x0E },
    { { 0, 1, 1, 1 }, { 0, 0, 1, 2 }, { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 0 } }, 1, 0x0E },
    { { 0, 1, 2, 3 }, { 0, 0, 0, 0 }, { { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 } }, 0, 0x0F }
};

static const char* const k_pcm16_format_names[5] = { "WAV8 MONO", "WAV8 STEREO", "WAV16 MONO", "WAV16 STEREO", "SND" };

static float* scope_buffer = NULL;

static void draw_scope(const char* id, const s16* data, int stride, int count, float scale, ImVec2 size,
    const ImVec4& color);
static void draw_stereo_scope(const char* id, int source, float scale, ImVec2 size);
static bool draw_mute_button(const char* id, bool muted, const char* tooltip);
static bool draw_solo_button(const char* id, bool solo);
static void set_fm_solo(int channel);
static void set_pcm_solo(int channel);
static int get_fm_solo(YM3438* ym3438);
static int get_pcm_solo(RF5C68* rf5c68);
static void draw_fm_global(YM3438::YM3438_State* state);
static void setup_fm_columns(int last);
static void draw_timer_flags(bool load, bool enable, bool flag);
static void draw_fm_channel(YM3438* ym3438, int channel);
static void draw_algorithm(int algorithm);
static void draw_frequency(u16 f_number, u8 block, bool active);
static void draw_pcm_global(RF5C68::RF5C68_State* state);
static void draw_rf5c68_channels(RF5C68* rf5c68, const s16* const* buffers, int count);
static void center_row_text(float height);
static void draw_wave_ram(RF5C68* rf5c68);
static void draw_pcm16_control(Audio* audio);
static void draw_pcm16_dma(PCM16::PCM16_State* state);
static void draw_pcm16_buffer(PCM16::PCM16_State* state);
static void draw_pcm16_monitors(Audio* audio);
static void draw_midi_card(MidiCard* card);
static void draw_midi_outputs(MidiCard* card);
static void draw_midi_timer(MidiCard* card);
static void draw_midi_out(Audio* audio);
static void draw_volume_chip(Audio* audio, int chip);
static void setup_control_columns(void);
static void setup_pcm16_columns(void);
static void goto_pcm_ram(u32 offset);
static void goto_physical(u32 address);
static void draw_position(u32 lba, u32 pregap, bool valid);

void gui_debug_audio_init(void)
{
    scope_buffer = new float[GT_AUDIO_BUFFER_SIZE / 2];
}

void gui_debug_audio_destroy(void)
{
    SafeDeleteArray(scope_buffer);
}

void gui_debug_window_ym3438(void)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::SetNextWindowPos(ImVec2(202, 174), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(462, 528), ImGuiCond_FirstUseEver);
    ImGui::Begin("YM3438 FM", &config_debug.show_ym3438);

    Audio* audio = emu_get_core()->GetAudio();
    YM3438* ym3438 = audio->GetYM3438();
    YM3438::YM3438_State* state = ym3438->GetState();
    bool muted = audio->IsSourceMuted(Audio::AUDIO_SOURCE_FM);

    if (draw_mute_button("##fm_mute", muted, "Mute FM"))
        audio->SetSourceMute(Audio::AUDIO_SOURCE_FM, !muted);

    ImGui::SameLine();
    draw_stereo_scope("##fm_mix", Audio::AUDIO_SOURCE_FM, 1.0f / 32768.0f, ImVec2(200, 50));

    ImGui::PushFont(gui_default_font);
    draw_fm_global(state);
    ImGui::PopFont();

    ImGui::NewLine();

    if (ImGui::BeginTabBar("##fm_channels"))
    {
        for (int channel = 0; channel < YM3438_CHANNEL_COUNT; channel++)
        {
            char tab[8];
            snprintf(tab, sizeof(tab), "CH%d", channel + 1);

            if (ImGui::BeginTabItem(tab))
            {
                draw_fm_channel(ym3438, channel);
                ImGui::EndTabItem();
            }
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

void gui_debug_window_ym3438_registers(void)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::SetNextWindowPos(ImVec2(243, 241), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(386, 375), ImGuiCond_FirstUseEver);
    ImGui::Begin("YM3438 Registers", &config_debug.show_ym3438_registers);

    YM3438* ym3438 = emu_get_core()->GetAudio()->GetYM3438();
    u16 latch = ym3438->GetSelectedAddress();

    if (ImGui::BeginTabBar("##fm_register_parts"))
    {
        for (int part = 0; part < 2; part++)
        {
            if (!ImGui::BeginTabItem(part == 0 ? "PART 0" : "PART 1"))
                continue;

            ImGui::PushFont(gui_default_font);
            ImGui::TextColored(violet, "ADDRESS LATCH"); ImGui::SameLine();
            ImGui::TextColored(white, "PART %d $%02X", (latch >> 8) & 1, latch & 0xFF);

            ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;

            if (ImGui::BeginTable("##fm_registers", 17, flags))
            {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();

                for (int column = 0; column < 16; column++)
                {
                    ImGui::TableNextColumn();
                    ImGui::TextColored(cyan, " %X", column);
                }

                for (int row = 0; row < 16; row++)
                {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextColored(cyan, "%X0", row);

                    for (int column = 0; column < 16; column++)
                    {
                        u8 address = (u8)((row << 4) | column);
                        char name[64];
                        bool used = gui_debug_ym3438_register_name(part, address, name, sizeof(name));
                        bool latched = (latch >> 8) == part && (latch & 0xFF) == address;

                        ImGui::TableNextColumn();
                        ImGui::TextColored(latched ? yellow : used ? white : gray, "%02X",
                            ym3438->GetRegister((u16)((part << 8) | address)));

                        if (ImGui::IsItemHovered())
                        {
                            ImGui::BeginTooltip();
                            ImGui::TextColored(cyan, "PART %d $%02X", part, address);
                            ImGui::Text("%s", used ? name : "Unused");
                            ImGui::EndTooltip();
                        }
                    }
                }

                ImGui::EndTable();
            }

            ImGui::PopFont();
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

void gui_debug_window_rf5c68(void)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::SetNextWindowPos(ImVec2(284, 108), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(459, 611), ImGuiCond_FirstUseEver);
    ImGui::Begin("RF5C68 PCM", &config_debug.show_rf5c68);

    Audio* audio = emu_get_core()->GetAudio();
    RF5C68* rf5c68 = audio->GetRF5C68();
    bool muted = audio->IsSourceMuted(Audio::AUDIO_SOURCE_PCM);

    if (draw_mute_button("##pcm_mute", muted, "Mute PCM"))
        audio->SetSourceMute(Audio::AUDIO_SOURCE_PCM, !muted);

    ImGui::SameLine();
    draw_stereo_scope("##pcm_mix", Audio::AUDIO_SOURCE_PCM, 1.0f / 32768.0f, ImVec2(200, 50));

    ImGui::PushFont(gui_default_font);

    draw_pcm_global(rf5c68->GetState());

    ImGui::NewLine(); ImGui::TextColored(cyan, "CHANNELS"); ImGui::Separator();

    const s16* buffers[RF5C68_CHANNEL_COUNT];

    for (int i = 0; i < RF5C68_CHANNEL_COUNT; i++)
        buffers[i] = audio->GetPCMChannelBuffer(i);

    draw_rf5c68_channels(rf5c68, buffers, audio->GetFrameSamples() / 2);

    ImGui::NewLine(); ImGui::TextColored(cyan, "WAVE RAM"); ImGui::Separator();

    ImGui::PopFont();

    draw_wave_ram(rf5c68);

    ImGui::End();
    ImGui::PopStyleVar();
}

void gui_debug_window_pcm16(void)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::SetNextWindowPos(ImVec2(310, 128), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(306, 673), ImGuiCond_FirstUseEver);
    ImGui::Begin("16-bit PCM", &config_debug.show_pcm16);

    Audio* audio = emu_get_core()->GetAudio();
    PCM16::PCM16_State* state = audio->GetPCM16()->GetState();
    bool muted = audio->IsSourceMuted(Audio::AUDIO_SOURCE_PCM16);

    if (draw_mute_button("##pcm16_mute", muted, "Mute 16-bit PCM"))
        audio->SetSourceMute(Audio::AUDIO_SOURCE_PCM16, !muted);

    ImGui::SameLine();
    draw_stereo_scope("##pcm16_mix", Audio::AUDIO_SOURCE_PCM16, 1.0f / 32768.0f, ImVec2(125, 50));

    ImGui::PushFont(gui_default_font);

    draw_pcm16_control(audio);

    ImGui::NewLine(); ImGui::TextColored(cyan, "DMA"); ImGui::Separator();
    draw_pcm16_dma(state);

    ImGui::NewLine(); ImGui::TextColored(cyan, "BUFFER"); ImGui::Separator();
    draw_pcm16_buffer(state);

    ImGui::NewLine(); ImGui::TextColored(cyan, "MONITORS"); ImGui::Separator();
    draw_pcm16_monitors(audio);

    ImGui::PopFont();

    ImGui::End();
    ImGui::PopStyleVar();
}

void gui_debug_window_midi(void)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::SetNextWindowPos(ImVec2(330, 108), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(309, 618), ImGuiCond_FirstUseEver);
    ImGui::Begin("MIDI", &config_debug.show_midi);

    Audio* audio = emu_get_core()->GetAudio();
    MidiCard* card = audio->GetMidiCard();
    bool muted = audio->IsSourceMuted(Audio::AUDIO_SOURCE_MIDI);

    if (draw_mute_button("##midi_mute", muted, "Mute the built-in synths"))
        audio->SetSourceMute(Audio::AUDIO_SOURCE_MIDI, !muted);

    ImGui::SameLine();
    draw_stereo_scope("##midi_mix", Audio::AUDIO_SOURCE_MIDI, 1.0f / 32768.0f, ImVec2(125, 50));

    ImGui::PushFont(gui_default_font);

    draw_midi_card(card);

    ImGui::NewLine(); ImGui::TextColored(cyan, "OUTPUTS"); ImGui::Separator();
    draw_midi_outputs(card);

    ImGui::NewLine(); ImGui::TextColored(cyan, "TIMER"); ImGui::Separator();
    draw_midi_timer(card);

    ImGui::NewLine(); ImGui::TextColored(cyan, "MIDI OUT"); ImGui::Separator();
    draw_midi_out(audio);

    ImGui::PopFont();

    ImGui::End();
    ImGui::PopStyleVar();
}

void gui_debug_window_sound_control(void)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::SetNextWindowPos(ImVec2(125, 175), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(253, 557), ImGuiCond_FirstUseEver);
    ImGui::Begin("Sound Control", &config_debug.show_sound_control);

    ImGui::PushFont(gui_default_font);

    Audio* audio = emu_get_core()->GetAudio();
    Audio::Audio_State* state = audio->GetState();
    YM3438::YM3438_State* fm = audio->GetYM3438()->GetState();
    RF5C68::RF5C68_State* pcm = audio->GetRF5C68()->GetState();
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float space = ImGui::CalcTextSize(" ").x;

    ImGui::TextColored(cyan, "ELECTRONIC VOLUME"); ImGui::Separator();
    draw_volume_chip(audio, 0);
    ImGui::Spacing();
    draw_volume_chip(audio, 1);

    ImGui::NewLine(); ImGui::TextColored(cyan, "OUTPUT GATES"); ImGui::Separator();

    u8 mute = state->mute_control;
    u8 output = state->output_control;

    if (ImGui::BeginTable("##sound_gates", 3, flags))
    {
        setup_control_columns();

        ImGui::TableNextRow();
        gui_debug_grid_label("SOURCES");
        ImGui::TextColored(white, "$%02X", mute); ImGui::SameLine(0.0f, space);
        ImGui::TextColored((mute & 0x02) ? green : gray, "FM"); ImGui::SameLine(0.0f, space);
        ImGui::TextColored((mute & 0x01) ? green : gray, "PCM");
        ImGui::TableNextColumn();
        ImGui::TextColored(gray, "(04D5)");

        ImGui::TableNextRow();
        gui_debug_grid_label("OUTPUT");
        ImGui::TextColored(white, "$%02X", output); ImGui::SameLine(0.0f, space);
        ImGui::TextColored((output & 0x40) ? green : gray, "%-3s", (output & 0x40) ? "ON" : "OFF");
        ImGui::SameLine(0.0f, space);
        ImGui::TextColored((output & 0x80) ? gray : green, "LED");
        ImGui::TableNextColumn();
        ImGui::TextColored(gray, "(04EC)");

        ImGui::EndTable();
    }

    ImGui::NewLine(); ImGui::TextColored(cyan, "INTERRUPTS"); ImGui::Separator();

    if (ImGui::BeginTable("##sound_interrupts", 3, flags))
    {
        bool fm_cause = fm->timer_a_flag || fm->timer_b_flag;

        setup_control_columns();

        ImGui::TableNextRow();
        gui_debug_grid_label("CAUSE");
        ImGui::TextColored(fm_cause ? yellow : gray, "FM"); ImGui::SameLine(0.0f, space);
        ImGui::TextColored(pcm->irq_flags ? yellow : gray, "PCM");
        ImGui::TableNextColumn();
        ImGui::TextColored(gray, "(04E9)");

        ImGui::TableNextRow();
        gui_debug_grid_label("FM TIMERS");
        ImGui::TextColored(fm->timer_a_flag ? yellow : gray, "A"); ImGui::SameLine(0.0f, space);
        ImGui::TextColored(fm->timer_b_flag ? yellow : gray, "B");

        ImGui::TableNextRow();
        gui_debug_grid_label("PCM MASK");
        ImGui::TextColored(white, BYTE_TO_BINARY_PATTERN_SPACED, BYTE_TO_BINARY(pcm->irq_mask));
        ImGui::TableNextColumn();
        ImGui::TextColored(gray, "(04EA)");

        ImGui::TableNextRow();
        gui_debug_grid_label("PCM FLAGS");
        ImGui::TextColored(pcm->irq_flags ? yellow : white, BYTE_TO_BINARY_PATTERN_SPACED, BYTE_TO_BINARY(pcm->irq_flags));
        ImGui::TableNextColumn();
        ImGui::TextColored(gray, "(04EB)");

        ImGui::EndTable();
    }

    ImGui::NewLine(); ImGui::TextColored(cyan, "DEBUGGER MUTES"); ImGui::Separator();

    ImGui::PopFont();

    static const char* sources[Audio::AUDIO_SOURCE_COUNT] = { "FM", "PCM", "CD-DA", "Buzzer", "16-bit PCM" };

    if (ImGui::BeginTable("##debugger_mutes", 2, flags))
    {
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("0").x * 11);

        for (int i = 0; i < Audio::AUDIO_SOURCE_COUNT; i++)
        {
            bool muted = audio->IsSourceMuted(i);

            ImGui::TableNextColumn();

            if (ImGui::Checkbox(sources[i], &muted))
                audio->SetSourceMute(i, muted);
        }

        ImGui::EndTable();
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

void gui_debug_window_cdrom_audio(void)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::SetNextWindowPos(ImVec2(166, 242), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(249, 371), ImGuiCond_FirstUseEver);
    ImGui::Begin("CD Audio", &config_debug.show_cdrom_audio);

    GeartownsCore* core = emu_get_core();
    Audio* audio = core->GetAudio();
    CdRomAudio* cdrom_audio = core->GetCDROMAudio();
    CdRomAudio::CdRomAudio_State* state = cdrom_audio->GetState();
    CdRomMedia* media = core->GetCDROMMedia();
    bool muted = audio->IsSourceMuted(Audio::AUDIO_SOURCE_CDDA);
    bool active = state->play_state != CdRomAudio::CDROM_AUDIO_IDLE;

    if (draw_mute_button("##cdda_mute", muted, "Mute CD-DA"))
        audio->SetSourceMute(Audio::AUDIO_SOURCE_CDDA, !muted);

    ImGui::SameLine();
    draw_stereo_scope("##cdda_mix", Audio::AUDIO_SOURCE_CDDA, 1.0f / 32768.0f, ImVec2(95, 50));

    ImGui::PushFont(gui_default_font);

    float character = ImGui::CalcTextSize("0").x;
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    s32 track = !emu_is_media_loading() && media->IsReady() && active ?
        media->FindTrackFromLBA(state->current_lba, true) : -1;

    ImGui::TextColored(cyan, "PLAYBACK"); ImGui::Separator();

    if (ImGui::BeginTable("##cdda_playback", 2, flags))
    {
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 9);
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 8);

        ImGui::TableNextRow();
        gui_debug_grid_label("STATE");
        ImGui::TextColored(active ? blue : gray, "%s", k_debug_cdda_play_states[state->play_state % 3]);

        ImGui::TableNextRow();
        gui_debug_grid_label("END");
        ImGui::TextColored(active ? white : gray, "%s", state->repeat ? "REPEAT" : "STOP");

        ImGui::TableNextRow();
        gui_debug_grid_label("TRACK");

        if (track >= 0)
            ImGui::TextColored(orange, "%02d", track + 1);
        else
            ImGui::TextColored(gray, "--");

        ImGui::EndTable();
    }

    ImGui::NewLine(); ImGui::TextColored(cyan, "POSITION"); ImGui::Separator();

    if (ImGui::BeginTable("##cdda_position", 3, flags))
    {
        static const char* rows[3] = { "START", "STOP", "CURRENT" };
        u32 values[3] = { state->start_lba, state->end_lba, state->current_lba };

        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, character * 9);
        ImGui::TableSetupColumn("LBA", ImGuiTableColumnFlags_WidthFixed, character * 7);
        ImGui::TableSetupColumn("MSF", ImGuiTableColumnFlags_WidthFixed, character * 9);
        ImGui::TableHeadersRow();

        for (int i = 0; i < 3; i++)
        {
            ImGui::TableNextRow();
            gui_debug_grid_label(rows[i]);
            draw_position(values[i], 150, active);
        }

        u32 track_start = track >= 0 ? media->GetTracks()[track].start_lba : 0;

        ImGui::TableNextRow();
        gui_debug_grid_label("TRACK POS");

        if ((track >= 0) && (state->current_lba < track_start))
        {
            GT_CdRomMSF pregap;
            LbaToMsf(track_start - state->current_lba, &pregap);
            ImGui::TextColored(yellow, "-%u", track_start - state->current_lba);
            ImGui::TableNextColumn();
            ImGui::TextColored(yellow, "-%02u:%02u:%02u", pregap.minutes, pregap.seconds, pregap.frames);
        }
        else
            draw_position(state->current_lba - MIN(state->current_lba, track_start), 0, track >= 0);

        ImGui::EndTable();
    }

    ImGui::NewLine(); ImGui::TextColored(cyan, "VOLUME"); ImGui::Separator();

    if (ImGui::BeginTable("##cdda_volume", 2, flags))
    {
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 9);
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 8);

        for (int channel = 0; channel < 2; channel++)
        {
            s32 gain = audio->GetVolumeGain(1, channel);

            ImGui::TableNextRow();
            gui_debug_grid_label(channel == 0 ? "LEFT" : "RIGHT");

            if (gain > 0)
                ImGui::TextColored(white, "%.1f dB", 20.0 * log10((double)gain / 32768.0));
            else
                ImGui::TextColored(gray, "MUTE");
        }

        ImGui::EndTable();
    }

    ImGui::PopFont();

    ImGui::End();
    ImGui::PopStyleVar();
}

static void draw_scope(const char* id, const s16* data, int stride, int count, float scale, ImVec2 size,
    const ImVec4& color)
{
    count = MIN(count, GT_AUDIO_BUFFER_SIZE / 2);

    for (int i = 0; i < count; i++)
        scope_buffer[i] = CLAMP((float)data[i * stride] * scale, -1.0f, 1.0f);

    // A fixed density keeps the wave shape at any scope width, wider scopes just show more samples
    int window = CLAMP((int)(size.x * k_scope_samples_per_pixel), 1, MAX(count, 1));
    int half = window / 2;
    int trigger = half;

    for (int i = MAX(half, 1); i + window - half <= count; i++)
    {
        if (scope_buffer[i - 1] < 0.0f && scope_buffer[i] >= 0.0f)
        {
            trigger = i;
            break;
        }
    }

    int x_min = trigger - half;
    int x_max = x_min + window;
    ImPlotAxisFlags flags = ImPlotAxisFlags_NoGridLines | ImPlotAxisFlags_NoTickLabels | ImPlotAxisFlags_NoLabel |
        ImPlotAxisFlags_NoHighlight | ImPlotAxisFlags_Lock | ImPlotAxisFlags_NoTickMarks;
    ImPlotSpec spec;
    spec.LineColor = color;
    spec.LineWeight = 1.0f;

    ImPlot::PushStyleVar(ImPlotStyleVar_PlotPadding, ImVec2(1, 1));

    if (ImPlot::BeginPlot(id, size, ImPlotFlags_CanvasOnly))
    {
        ImPlot::SetupAxes("x", "y", flags, flags);
        ImPlot::SetupAxesLimits(x_min, x_max, -1.0f, 1.0f, ImPlotCond_Always);

        if (count > 0)
            ImPlot::PlotLine("Wave", scope_buffer, count, 1.0, 0.0, spec);

        ImPlot::EndPlot();
    }

    ImPlot::PopStyleVar();
}

static void draw_stereo_scope(const char* id, int source, float scale, ImVec2 size)
{
    Audio* audio = emu_get_core()->GetAudio();
    const s16* buffer = audio->GetSourceBuffer(source);
    int count = audio->GetFrameSamples() / 2;
    char left_id[32];
    char right_id[32];
    snprintf(left_id, sizeof(left_id), "%s_left", id);
    snprintf(right_id, sizeof(right_id), "%s_right", id);

    draw_scope(left_id, buffer, 2, count, scale, size, accent);
    ImGui::SameLine();
    draw_scope(right_id, buffer + 1, 2, count, scale, size, accent);
}

static bool draw_mute_button(const char* id, bool muted, const char* tooltip)
{
    char label[48];
    snprintf(label, sizeof(label), "%s%s", muted ? ICON_MD_MUSIC_OFF : ICON_MD_MUSIC_NOTE, id);

    ImGui::PushFont(gui_material_icons_font);
    ImGui::PushStyleColor(ImGuiCol_Text, muted ? mid_gray : white);
    bool pressed = ImGui::Button(label);
    ImGui::PopStyleColor();
    ImGui::PopFont();

    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
        ImGui::PushFont(gui_roboto_font);
        ImGui::SetTooltip("%s", tooltip);
        ImGui::PopFont();
    }

    return pressed;
}

static bool draw_solo_button(const char* id, bool solo)
{
    char label[48];
    snprintf(label, sizeof(label), "%s%s", ICON_MD_STAR, id);

    ImGui::PushFont(gui_material_icons_font);
    ImGui::PushStyleColor(ImGuiCol_Text, solo ? yellow : white);
    bool pressed = ImGui::Button(label);
    ImGui::PopStyleColor();
    ImGui::PopFont();

    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
        ImGui::PushFont(gui_roboto_font);
        ImGui::SetTooltip("Solo Channel");
        ImGui::PopFont();
    }

    return pressed;
}

static void set_fm_solo(int channel)
{
    YM3438* ym3438 = emu_get_core()->GetAudio()->GetYM3438();
    int solo = get_fm_solo(ym3438) == channel ? -1 : channel;

    for (int i = 0; i < YM3438_CHANNEL_COUNT; i++)
        ym3438->SetChannelMute(i, solo >= 0 && i != solo);
}

static void set_pcm_solo(int channel)
{
    RF5C68* rf5c68 = emu_get_core()->GetAudio()->GetRF5C68();
    int solo = get_pcm_solo(rf5c68) == channel ? -1 : channel;

    for (int i = 0; i < RF5C68_CHANNEL_COUNT; i++)
        rf5c68->SetChannelMute(i, solo >= 0 && i != solo);
}

static int get_fm_solo(YM3438* ym3438)
{
    int solo = -1;

    for (int i = 0; i < YM3438_CHANNEL_COUNT; i++)
    {
        if (ym3438->IsChannelMuted(i))
            continue;

        if (solo >= 0)
            return -1;

        solo = i;
    }

    return solo;
}

static int get_pcm_solo(RF5C68* rf5c68)
{
    int solo = -1;

    for (int i = 0; i < RF5C68_CHANNEL_COUNT; i++)
    {
        if (rf5c68->IsChannelMuted(i))
            continue;

        if (solo >= 0)
            return -1;

        solo = i;
    }

    return solo;
}

static void draw_fm_global(YM3438::YM3438_State* state)
{
    double lfo_rate = k_ym3438_sample_rate / (128.0 * (k_debug_ym3438_lfo_cycles[state->lfo_frequency & 7] + 1));
    double timer_a = (1024 - state->timer_a_register) * 1000.0 / k_ym3438_sample_rate;
    double timer_b = (256 - state->timer_b_register) * 16 * 1000.0 / k_ym3438_sample_rate;
    float space = ImGui::CalcTextSize(" ").x;

    ImGui::TextColored(cyan, "GLOBAL"); ImGui::Separator();

    if (!ImGui::BeginTable("##fm_global", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX))
        return;

    setup_fm_columns(17);

    ImGui::TableNextRow();
    gui_debug_grid_label("LFO");
    ImGui::TextColored(state->lfo_enabled ? green : gray, "%-3s", state->lfo_enabled ? "ON" : "OFF");
    ImGui::SameLine(0.0f, space);
    ImGui::TextColored(white, "%.2f Hz", lfo_rate);
    gui_debug_grid_label("TIMER A");
    ImGui::TextColored(white, "%-4d", state->timer_a_register); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(white, "%.3f ms", timer_a);

    ImGui::TableNextRow();
    gui_debug_grid_label("CH3 MODE");
    ImGui::TextColored(blue, "%s", k_debug_ym3438_ch3_mode_names[state->channel_3_mode & 3]);
    gui_debug_grid_label("");
    draw_timer_flags(state->timer_a_load, state->timer_a_enable, state->timer_a_flag);

    ImGui::TableNextRow();
    gui_debug_grid_label("DAC");
    ImGui::TextColored(state->dac_enabled ? green : gray, "%-3s", state->dac_enabled ? "ON" : "OFF");
    ImGui::SameLine(0.0f, space);
    ImGui::TextColored(white, "$%02X", (u8)((state->dac_data / 2) + 128));
    gui_debug_grid_label("TIMER B");
    ImGui::TextColored(white, "%-4d", state->timer_b_register); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(white, "%.3f ms", timer_b);

    ImGui::TableNextRow();
    gui_debug_grid_label("STATUS");
    ImGui::TextColored(white, "$%02X", state->status); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(state->busy_cycles ? yellow : gray, "BUSY");
    gui_debug_grid_label("");
    draw_timer_flags(state->timer_b_load, state->timer_b_enable, state->timer_b_flag);

    ImGui::EndTable();
}

// The global and channel grids share the label columns, so their values line up across the window
static void setup_fm_columns(int last)
{
    float character = ImGui::CalcTextSize("0").x;

    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 9);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 15);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 9);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * last);
}

static void draw_timer_flags(bool load, bool enable, bool flag)
{
    float space = ImGui::CalcTextSize(" ").x;

    ImGui::TextColored(load ? green : gray, "LOAD"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(enable ? green : gray, "ENABLE"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(flag ? yellow : gray, "FLAG");
}

static void draw_fm_channel(YM3438* ym3438, int channel)
{
    Audio* audio = emu_get_core()->GetAudio();
    YM3438::YM3438_State* state = ym3438->GetState();
    YM3438::YM3438_Channel& ch = state->channels[channel];
    bool muted = ym3438->IsChannelMuted(channel);
    bool special = channel == 2 && state->channel_3_mode != 0;
    char id[32];

    ImGui::BeginGroup();
    snprintf(id, sizeof(id), "##fm_mute%d", channel);

    if (draw_mute_button(id, muted, "Mute Channel"))
        ym3438->SetChannelMute(channel, !muted);

    snprintf(id, sizeof(id), "##fm_solo%d", channel);

    if (draw_solo_button(id, get_fm_solo(ym3438) == channel))
        set_fm_solo(channel);

    ImGui::EndGroup();

    ImGui::SameLine();
    snprintf(id, sizeof(id), "##fm_scope%d", channel);
    draw_scope(id, audio->GetFMChannelBuffer(channel), 1, audio->GetFrameSamples() / 2, 1.0f / 256.0f,
        ImVec2(160, 50), white);

    ImGui::PushFont(gui_default_font);

    ImGui::SameLine(0, 20);
    draw_algorithm(ch.algorithm);

    float space = ImGui::CalcTextSize(" ").x;
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;

    if (ImGui::BeginTable("##fm_channel", 4, flags))
    {
        setup_fm_columns(3);

        ImGui::TableNextRow();
        gui_debug_grid_label("KEY ON");

        for (int i = 0; i < YM3438_OPERATOR_COUNT; i++)
        {
            if (i > 0)
                ImGui::SameLine(0.0f, space);

            ImGui::TextColored(ch.operators[i].key_on ? green : gray, "OP%d", i + 1);
        }

        gui_debug_grid_label("ALGORITHM");
        ImGui::TextColored(white, "%d", ch.algorithm);

        ImGui::TableNextRow();
        gui_debug_grid_label("F-NUMBER");
        ImGui::TextColored(white, "$%03X", ch.f_number);
        gui_debug_grid_label("FEEDBACK");
        ImGui::TextColored(white, "%d", ch.feedback);

        ImGui::TableNextRow();
        gui_debug_grid_label("BLOCK");
        ImGui::TextColored(white, "%d", ch.block);
        gui_debug_grid_label("PAN");
        ImGui::TextColored(ch.pan_left ? green : gray, "L"); ImGui::SameLine(0.0f, space);
        ImGui::TextColored(ch.pan_right ? green : gray, "R");

        ImGui::TableNextRow();
        gui_debug_grid_label("NOTE");
        draw_frequency(ch.f_number, ch.block, true);
        gui_debug_grid_label("AMS/PMS");
        ImGui::TextColored(white, "%d/%d", ch.amplitude_modulation, ch.phase_modulation);

        ImGui::EndTable();
    }

    if (ImGui::BeginTable("##fm_ch3", 2, flags))
    {
        float character = ImGui::CalcTextSize("0").x;
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 9);
        ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 23);

        for (int i = 0; i < 3; i++)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextColored(special ? violet : gray, "CH3 OP%d", i + 1);
            ImGui::TableNextColumn();

            if (channel == 2)
            {
                ImGui::TextColored(special ? white : gray, "$%03X %d", ch.special_f_number[i], ch.special_block[i]);
                ImGui::SameLine(0.0f, space * 2.0f);
                draw_frequency(ch.special_f_number[i], ch.special_block[i], special);
            }
            else
                ImGui::TextColored(gray, "--");
        }

        ImGui::EndTable();
    }

    ImGui::NewLine();

    if (ImGui::BeginTable("##fm_operators", 14, flags | ImGuiTableFlags_BordersInnerV))
    {
        static const char* headers[14] =
        {
            "OP", "DT", "MUL", "TL", "KS", "AR", "D1R", "D2R", "D1L", "RR", "AM", "SSG", "EG", "LEVEL"
        };

        for (int i = 0; i < 14; i++)
            ImGui::TableSetupColumn(headers[i]);

        ImGui::TableHeadersRow();

        for (int i = 0; i < YM3438_OPERATOR_COUNT; i++)
        {
            YM3438::YM3438_Operator& op = ch.operators[i];
            u32 attenuation = MIN((u32)ym3438->GetEnvelopeOutput(op) + ((u32)op.total_level << 3),
                (u32)k_ym3438_envelope_max);
            float level = 1.0f - (float)attenuation / (float)k_ym3438_envelope_max;
            bool silent = attenuation >= (u32)k_ym3438_envelope_max;
            int envelope = op.state & 3;
            ImVec4 envelope_color = silent ? gray : envelope == 0 ? green : envelope == 1 ? orange :
                envelope == 2 ? yellow : red;

            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextColored(cyan, "OP%d", i + 1);
            ImGui::TableNextColumn(); ImGui::TextColored(white, "%d", op.detune);
            ImGui::TableNextColumn(); ImGui::TextColored(white, "%d", op.multiple);
            ImGui::TableNextColumn(); ImGui::TextColored(white, "%d", op.total_level);
            ImGui::TableNextColumn(); ImGui::TextColored(white, "%d", op.key_scale);
            ImGui::TableNextColumn(); ImGui::TextColored(white, "%d", op.attack_rate);
            ImGui::TableNextColumn(); ImGui::TextColored(white, "%d", op.decay_rate);
            ImGui::TableNextColumn(); ImGui::TextColored(white, "%d", op.sustain_rate);
            ImGui::TableNextColumn(); ImGui::TextColored(white, "%d", op.sustain_level);
            ImGui::TableNextColumn(); ImGui::TextColored(white, "%d", op.release_rate);
            ImGui::TableNextColumn(); ImGui::TextColored(op.amplitude_modulation_enabled ? green : gray, "%s",
                op.amplitude_modulation_enabled ? "ON" : "OFF");
            ImGui::TableNextColumn(); ImGui::TextColored((op.ssg_envelope & 0x08) ? white : gray, "$%X", op.ssg_envelope);
            ImGui::TableNextColumn(); ImGui::TextColored(envelope_color, "%s", k_debug_ym3438_envelope_names[envelope]);
            ImGui::TableNextColumn();
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, op.key_on ? green : gray);
            ImGui::ProgressBar(level, ImVec2(60, ImGui::GetTextLineHeight()), "");
            ImGui::PopStyleColor();

            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("ENVELOPE $%03X", op.envelope);
        }

        ImGui::EndTable();
    }

    ImGui::PopFont();
}

// Sized from the font, so the boxes fit their numbers at any debug font size
static void draw_algorithm(int algorithm)
{
    const AlgorithmLayout& layout = k_algorithm_layouts[algorithm & 7];
    float box = ImGui::GetTextLineHeight() + 2.0f;
    float cell = box + 5.0f;
    ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    ImVec2 centers[4];

    for (int i = 0; i < 4; i++)
        centers[i] = ImVec2(origin.x + layout.x[i] * cell + box * 0.5f, origin.y + layout.y[i] * cell + box * 0.5f);

    for (int i = 0; i < layout.link_count; i++)
        draw_list->AddLine(centers[layout.links[i][0]], centers[layout.links[i][1]], ImColor(mid_gray), 1.0f);

    for (int i = 0; i < 4; i++)
    {
        bool carrier = IS_SET_BIT(layout.carriers, i);
        ImVec2 box_min(centers[i].x - box * 0.5f, centers[i].y - box * 0.5f);
        ImVec2 box_max(centers[i].x + box * 0.5f, centers[i].y + box * 0.5f);
        char text[2] = { (char)('1' + i), 0 };
        ImVec2 text_size = ImGui::CalcTextSize(text);

        draw_list->AddRectFilled(box_min, box_max, ImColor(ImGui::GetStyleColorVec4(ImGuiCol_WindowBg)));
        draw_list->AddRect(box_min, box_max, ImColor(carrier ? green : orange));
        draw_list->AddText(ImVec2(centers[i].x - text_size.x * 0.5f, centers[i].y - text_size.y * 0.5f), ImColor(white),
            text);
    }

    ImGui::Dummy(ImVec2(3 * cell + box, 2 * cell + box));

    if (ImGui::IsItemHovered())
    {
        ImGui::PushFont(gui_roboto_font);
        ImGui::SetTooltip("Algorithm %d\nCarriers in green, modulators in orange", algorithm);
        ImGui::PopFont();
    }
}

static void draw_frequency(u16 f_number, u8 block, bool active)
{
    double hz = (double)f_number * (double)(1 << block) * k_ym3438_sample_rate / (double)(1 << 21);

    if (f_number == 0 || hz < 8.0)
    {
        ImGui::TextColored(gray, "--");
        return;
    }

    int midi = (int)floor(69.0 + 12.0 * log2(hz / 440.0) + 0.5);
    int note = ((midi % 12) + 12) % 12;
    char name[16];
    snprintf(name, sizeof(name), "%s%d", k_debug_note_names[note], midi / 12 - 1);

    ImGui::TextColored(active ? orange : gray, "%-4s", name); ImGui::SameLine(0.0f, ImGui::CalcTextSize(" ").x);
    ImGui::TextColored(active ? white : gray, "%.2f Hz", hz);
}

static void draw_pcm_global(RF5C68::RF5C68_State* state)
{
    float character = ImGui::CalcTextSize("0").x;
    u8 enables = 0;

    for (int i = 0; i < RF5C68_CHANNEL_COUNT; i++)
        enables |= state->channels[i].enabled ? (u8)(1 << i) : 0;

    ImGui::TextColored(cyan, "GLOBAL"); ImGui::Separator();

    if (!ImGui::BeginTable("##pcm_global", 6, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX))
        return;

    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 7);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 10);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 12);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 4);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 9);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 9);

    ImGui::TableNextRow();
    gui_debug_grid_label("SOUND");
    ImGui::TextColored(state->enabled ? green : gray, "%s", state->enabled ? "ON" : "OFF");
    gui_debug_grid_label("CHANNEL BANK");
    ImGui::TextColored(white, "%d", state->channel_bank + 1);
    gui_debug_grid_label("WAVE BANK");
    ImGui::TextColored(white, "%X", state->wave_bank); ImGui::SameLine(0.0f, character);
    ImGui::TextColored(gray, "($%04X)", state->wave_bank << 12);

    ImGui::TableNextRow();
    gui_debug_grid_label("ENABLES");
    ImGui::TextColored(white, BYTE_TO_BINARY_PATTERN_SPACED, BYTE_TO_BINARY(enables));
    gui_debug_grid_label("IRQ MASK");
    ImGui::TextColored(white, "$%02X", state->irq_mask);
    gui_debug_grid_label("IRQ FLAGS");
    ImGui::TextColored(state->irq_flags ? yellow : white, "$%02X", state->irq_flags);

    ImGui::EndTable();
}

// The mute buttons set the row height, so the text and scopes are centered on them
static void draw_rf5c68_channels(RF5C68* rf5c68, const s16* const* buffers, int count)
{
    RF5C68::RF5C68_State* state = rf5c68->GetState();
    ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;

    ImGui::PushFont(gui_material_icons_font);
    float height = ImGui::GetFrameHeight();
    ImGui::PopFont();

    if (!ImGui::BeginTable("##pcm_channels", 10, flags))
        return;

    static const char* headers[10] = { "CH", "", "SCOPE", "ON", "ENV", "PAN", "FD", "LS", "ST", "ADDRESS" };

    for (int i = 0; i < 10; i++)
        ImGui::TableSetupColumn(headers[i]);

    ImGui::TableHeadersRow();

    for (int i = 0; i < RF5C68_CHANNEL_COUNT; i++)
    {
        RF5C68::RF5C68_Channel& ch = state->channels[i];
        bool muted = rf5c68->IsChannelMuted(i);
        bool sounding = state->enabled && ch.enabled;
        u32 address = ch.address >> k_rf5c68_address_fraction_bits;
        char id[32];

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        center_row_text(height);
        ImGui::TextColored(orange, "%d", i + 1);

        ImGui::TableNextColumn();
        snprintf(id, sizeof(id), "##pcm_mute%d", i);

        if (draw_mute_button(id, muted, "Mute Channel"))
            rf5c68->SetChannelMute(i, !muted);

        ImGui::SameLine(0, 2);
        snprintf(id, sizeof(id), "##pcm_solo%d", i);

        if (draw_solo_button(id, get_pcm_solo(rf5c68) == i))
            set_pcm_solo(i);

        ImGui::TableNextColumn();
        snprintf(id, sizeof(id), "##pcm_scope%d", i);
        draw_scope(id, buffers[i], 1, count, 1.0f / 16384.0f, ImVec2(60, height), white);

        ImGui::TableNextColumn();
        center_row_text(height);
        ImGui::TextColored(sounding ? green : gray, "%s", ch.enabled ? "ON" : "OFF");
        ImGui::TableNextColumn();
        center_row_text(height);
        ImGui::TextColored(white, "$%02X", ch.envelope);
        ImGui::TableNextColumn();
        center_row_text(height);
        ImGui::TextColored(white, "%X %X", ch.pan & 0x0F, ch.pan >> 4);
        ImGui::TableNextColumn();
        center_row_text(height);
        ImGui::TextColored(white, "$%04X", ch.step);

        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%.1f Hz PLAYBACK RATE", k_rf5c68_sample_rate * ch.step / 2048.0);

        ImGui::TableNextColumn();
        center_row_text(height);
        ImGui::TextColored(white, "$%04X", ch.loop_start);
        ImGui::TableNextColumn();
        center_row_text(height);
        ImGui::TextColored(white, "$%02X", ch.start);
        ImGui::TableNextColumn();
        center_row_text(height);
        ImGui::TextColored(sounding ? cyan : gray, "$%04X", address);

        if (ImGui::IsItemClicked())
            goto_pcm_ram(address);
    }

    ImGui::EndTable();
}

static void center_row_text(float height)
{
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (height - ImGui::GetTextLineHeight()) * 0.5f);
}

static void draw_wave_ram(RF5C68* rf5c68)
{
    static float wave[4096];
    static const char k_banks[] = "0\0" "1\0" "2\0" "3\0" "4\0" "5\0" "6\0" "7\0" "8\0" "9\0" "A\0" "B\0" "C\0" "D\0"
        "E\0" "F\0";
    RF5C68::RF5C68_State* state = rf5c68->GetState();
    int bank = CLAMP(config_debug.rf5c68_wave_bank, 0, 15);
    u32 base = (u32)bank << 12;
    ImGuiStyle& style = ImGui::GetStyle();

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Bank");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::CalcTextSize("F").x + style.FramePadding.x * 2.0f + ImGui::GetFrameHeight());
    ImGui::Combo("##pcm_wave_bank", &config_debug.rf5c68_wave_bank, k_banks);
    ImGui::SameLine();
    ImGui::TextColored(gray, "$%04X-$%04X", base, base + 0x0FFF);
    ImGui::SameLine();

    float legend_width = ImGui::CalcTextSize("PLAY POSITION").x + style.ItemSpacing.x + ImGui::CalcTextSize("LOOP START").x;
    float legend_offset = ImGui::GetContentRegionAvail().x - legend_width;

    if (legend_offset > 0.0f)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + legend_offset);

    ImGui::TextColored(green, "PLAY POSITION"); ImGui::SameLine();
    ImGui::TextColored(yellow, "LOOP START");

    for (int i = 0; i < 4096; i++)
    {
        u8 sample = state->wave_ram[base + i];
        wave[i] = sample == 0xFF ? 0.0f : ((sample & 0x80) ? 1.0f : -1.0f) * (float)(sample & 0x7F) / 127.0f;
    }

    ImPlotAxisFlags flags = ImPlotAxisFlags_NoGridLines | ImPlotAxisFlags_NoTickLabels | ImPlotAxisFlags_NoLabel |
        ImPlotAxisFlags_NoHighlight | ImPlotAxisFlags_Lock | ImPlotAxisFlags_NoTickMarks;
    ImPlotSpec spec;
    spec.LineColor = orange;
    spec.LineWeight = 1.0f;

    ImGui::PushFont(gui_default_font);
    ImPlot::PushStyleVar(ImPlotStyleVar_PlotPadding, ImVec2(1, 1));

    if (ImPlot::BeginPlot("##pcm_wave_ram", ImVec2(-1, 96), ImPlotFlags_CanvasOnly))
    {
        ImPlot::SetupAxes("x", "y", flags, flags);
        ImPlot::SetupAxesLimits(0, 4096, -1.0f, 1.0f, ImPlotCond_Always);
        ImPlot::PlotLine("Wave", wave, 4096, 1.0, 0.0, spec);

        ImPlotSpec position_spec;
        position_spec.LineColor = green;
        ImPlotSpec loop_spec;
        loop_spec.LineColor = yellow;

        for (int i = 0; i < RF5C68_CHANNEL_COUNT; i++)
        {
            RF5C68::RF5C68_Channel& ch = state->channels[i];
            u32 position = ch.address >> k_rf5c68_address_fraction_bits;
            char label[16];

            if (state->enabled && ch.enabled && (position & 0xF000) == base)
            {
                double x = (double)(position & 0x0FFF);
                snprintf(label, sizeof(label), "##position%d", i);
                ImPlot::TagX(x, green, "%d", i + 1);
                ImPlot::PlotInfLines(label, &x, 1, position_spec);
            }

            if ((u32)(ch.loop_start & 0xF000) == base)
            {
                double x = (double)(ch.loop_start & 0x0FFF);
                snprintf(label, sizeof(label), "##loop%d", i);
                ImPlot::PlotInfLines(label, &x, 1, loop_spec);
            }
        }

        if (ImPlot::IsPlotHovered())
        {
            ImPlotPoint mouse = ImPlot::GetPlotMousePos();
            u32 offset = base + (u32)CLAMP((int)mouse.x, 0, 4095);
            ImGui::BeginTooltip();
            ImGui::TextColored(white, "$%04X: $%02X", offset, state->wave_ram[offset]);
            ImGui::PushFont(gui_roboto_font);
            ImGui::TextUnformatted("Click to open in Memory Workspace");
            ImGui::PopFont();
            ImGui::EndTooltip();

            if (ImGui::IsMouseClicked(0))
                goto_pcm_ram(offset);
        }

        ImPlot::EndPlot();
    }

    ImPlot::PopStyleVar();

    ImGui::NewLine();
    ImGui::PopFont();
}

// Both chips share the column widths, so their tables line up
static void draw_volume_chip(Audio* audio, int chip)
{
    Audio::Audio_State* state = audio->GetState();
    float character = ImGui::CalcTextSize("0").x;
    char id[32];
    snprintf(id, sizeof(id), "##volume%d", chip);

    ImGui::TextColored(violet, "VOLUME %d", chip + 1); ImGui::SameLine();
    ImGui::TextColored(gray, "(%04X)", 0x04E0 + chip * 2); ImGui::SameLine();
    ImGui::TextColored(violet, " COM"); ImGui::SameLine();
    ImGui::TextColored(white, "%d", state->volume_channel[chip]);

    ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;

    if (!ImGui::BeginTable(id, 5, flags))
        return;

    ImGui::TableSetupColumn("CH", ImGuiTableColumnFlags_WidthFixed, character * 6);
    ImGui::TableSetupColumn("DATA", ImGuiTableColumnFlags_WidthFixed, character * 4);
    ImGui::TableSetupColumn("EN", ImGuiTableColumnFlags_WidthFixed, character * 3);
    ImGui::TableSetupColumn("FIXED", ImGuiTableColumnFlags_WidthFixed, character * 6);
    ImGui::TableSetupColumn("GAIN", ImGuiTableColumnFlags_WidthFixed, character * 9);
    ImGui::TableHeadersRow();

    for (int channel = 0; channel < AUDIO_VOLUME_CHANNELS; channel++)
    {
        u8 control = state->volume_control[chip][channel];
        s32 gain = audio->GetVolumeGain(chip, channel);

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextColored(orange, "%d", channel);

        if (chip == 1 && channel < 2)
        {
            ImGui::SameLine(0.0f, character);
            ImGui::TextColored(gray, "%s", channel == 0 ? "CD L" : "CD R");
        }
        else if (chip == 0 && channel >= 2 && audio->GetPCM16()->IsFitted())
        {
            ImGui::SameLine(0.0f, character);
            ImGui::TextColored(gray, "%s", channel == 2 ? "AD L" : "AD R");
        }

        ImGui::TableNextColumn();
        ImGui::TextColored(white, "$%02X", state->volume_data[chip][channel]);
        ImGui::TableNextColumn();
        ImGui::TextColored((control & 0x04) ? green : gray, "%s", (control & 0x04) ? "ON" : "OFF");
        ImGui::TableNextColumn();

        if (control & 0x10)
            ImGui::TextColored(white, "-32 dB");
        else if (control & 0x08)
            ImGui::TextColored(white, "0 dB");
        else
            ImGui::TextColored(gray, "--");

        ImGui::TableNextColumn();

        if (gain > 0)
            ImGui::TextColored(white, "%.1f dB", 20.0 * log10((double)gain / 32768.0));
        else
            ImGui::TextColored(gray, "MUTE");
    }

    ImGui::EndTable();
}

static void draw_pcm16_control(Audio* audio)
{
    PCM16* pcm16 = audio->GetPCM16();
    PCM16::PCM16_State* state = pcm16->GetState();
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float space = ImGui::CalcTextSize(" ").x;
    bool fitted = pcm16->IsFitted();
    u8 transfer = audio->PeekPCM16(0x051C, audio->GetState()->clocks);
    u8 causes = pcm16->GetIRQCauses();
    int line = pcm16->GetIRQLine();

    ImGui::TextColored(cyan, "CONTROL"); ImGui::Separator();

    if (!ImGui::BeginTable("##pcm16_control", 3, flags))
        return;

    setup_pcm16_columns();

    ImGui::TableNextRow();
    gui_debug_grid_label("DEVICE");
    ImGui::TextColored(fitted ? green : gray, "%s", fitted ? "FITTED" : "NOT FITTED");

    ImGui::TableNextRow();
    gui_debug_grid_label("DIRECTION");
    ImGui::TextColored(white, "%s", pcm16->IsRecording() ? "RECORD" : "PLAY");
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(051A)");

    ImGui::TableNextRow();
    gui_debug_grid_label("FORMAT");
    ImGui::TextColored(white, "%s", k_pcm16_format_names[pcm16->GetFormat()]);
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(0519)");

    ImGui::TableNextRow();
    gui_debug_grid_label("LEVEL LSB");
    ImGui::TextColored(white, "BIT %d", (state->mode & 0x07) + 1);

    ImGui::TableNextRow();
    gui_debug_grid_label("RATE");

    if (k_pcm16_rates[state->clock] != 0)
        ImGui::TextColored(white, "%.4f kHz", k_pcm16_rates[state->clock] / 2000.0);
    else
        ImGui::TextColored(red, "INVALID");

    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(0518)");

    ImGui::TableNextRow();
    gui_debug_grid_label("TRANSFER");

    if ((state->transfer_control & 0x01) != 0)
        ImGui::TextColored(gray, "STOPPED");
    else
        ImGui::TextColored(green, "%s", (state->transfer_control & 0x02) != 0 ? "SOFTWARE" : "DMA");

    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(051C)");

    ImGui::TableNextRow();
    gui_debug_grid_label("DATA PORT");
    ImGui::TextColored(white, "%s", pcm16->IsSoftwareTransfer() ? "TRANSFER" : "LEVEL MONITOR");
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(051A)");

    ImGui::TableNextRow();
    gui_debug_grid_label("READY");
    ImGui::TextColored((transfer & 0x80) ? gray : green, "A/D"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored((transfer & 0x40) ? gray : green, "D/A");

    ImGui::TableNextRow();
    gui_debug_grid_label("INTERRUPT");

    if (line >= 0)
        ImGui::TextColored(orange, "IRQ%d", line);
    else
        ImGui::TextColored(gray, "OFF");

    ImGui::TableNextRow();
    gui_debug_grid_label("CAUSES");
    ImGui::TextColored((causes & 0x10) ? yellow : gray, "DMA"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored((causes & 0x20) ? yellow : gray, "BUFFER"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored((causes & 0x40) ? yellow : gray, "INPUT");
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(0510)");

    ImGui::EndTable();
}

static void draw_pcm16_dma(PCM16::PCM16_State* state)
{
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float character = ImGui::CalcTextSize("0").x;
    float space = ImGui::CalcTextSize(" ").x;

    if (ImGui::BeginTable("##pcm16_dma", 4, flags))
    {
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, character * 10);
        ImGui::TableSetupColumn("BASE", ImGuiTableColumnFlags_WidthFixed, character * 10);
        ImGui::TableSetupColumn("CURRENT", ImGuiTableColumnFlags_WidthFixed, character * 10);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, character * 6);
        ImGui::TableHeadersRow();

        ImGui::TableNextRow();
        gui_debug_grid_label("ADDRESS");
        ImGui::TextColored(cyan, "$%08X", state->base_address);

        if (ImGui::IsItemClicked())
            goto_physical(state->base_address);

        ImGui::TableNextColumn();
        ImGui::TextColored(cyan, "$%08X", state->current_address);

        if (ImGui::IsItemClicked())
            goto_physical(state->current_address);

        ImGui::TableNextColumn();
        ImGui::TextColored(gray, "(0514)");

        ImGui::TableNextRow();
        gui_debug_grid_label("COUNT");
        ImGui::TextColored(white, "$%04X", state->base_count);
        ImGui::TableNextColumn();
        ImGui::TextColored(white, "$%04X", state->current_count);
        ImGui::TableNextColumn();
        ImGui::TextColored(gray, "(0512)");

        ImGui::EndTable();
    }

    if (!ImGui::BeginTable("##pcm16_dma_control", 3, flags))
        return;

    setup_pcm16_columns();

    ImGui::TableNextRow();
    gui_debug_grid_label("ACCESS");
    ImGui::TextColored(blue, "%s", state->bank != 0 ? "BASE" : "CURRENT");
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(0510)");

    ImGui::TableNextRow();
    gui_debug_grid_label("CONTROL");
    ImGui::TextColored((state->dma_control & 0x10) ? green : gray, "AUTOINIT"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored((state->dma_control & 0x02) ? green : gray, "IRQ"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(state->terminal_count ? yellow : gray, "END");
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(0511)");

    ImGui::EndTable();
}

static void draw_pcm16_buffer(PCM16::PCM16_State* state)
{
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float space = ImGui::CalcTextSize(" ").x;

    if (!ImGui::BeginTable("##pcm16_buffer", 3, flags))
        return;

    setup_pcm16_columns();

    ImGui::TableNextRow();
    gui_debug_grid_label("STAGES");
    ImGui::TextColored(white, "%2d", state->buffer_count); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(gray, "/ %d", PCM16_BUFFER_SIZE);
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(051B)");

    ImGui::TableNextRow();
    gui_debug_grid_label("ERRORS");
    ImGui::TextColored(state->overrun ? red : gray, "OVERRUN"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(state->underrun ? red : gray, "UNDERRUN");

    ImGui::TableNextRow();
    gui_debug_grid_label("ERROR IRQ");
    ImGui::TextColored((state->buffer_control & 0x80) ? green : gray, "%s", (state->buffer_control & 0x80) ? "ON" : "OFF");

    ImGui::TableNextRow();
    gui_debug_grid_label("MASKS");
    ImGui::TextColored((state->transfer_control & 0x02) ? orange : gray, "DREQ"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored((state->transfer_control & 0x01) ? orange : gray, "BUFFER");
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(051C)");

    ImGui::EndTable();
}

static void draw_pcm16_monitors(Audio* audio)
{
    PCM16::PCM16_State* state = audio->GetPCM16()->GetState();
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float space = ImGui::CalcTextSize(" ").x;
    u8 levels[2] = { state->level_left, state->level_right };

    if (!ImGui::BeginTable("##pcm16_monitors", 3, flags))
        return;

    setup_pcm16_columns();

    for (int i = 0; i < 2; i++)
    {
        ImGui::TableNextRow();
        gui_debug_grid_label(i == 0 ? "LEVEL L" : "LEVEL R");
        ImGui::TextColored(white, "$%02X", levels[i] & 0x7F); ImGui::SameLine(0.0f, space);
        ImGui::TextColored((levels[i] & 0x80) ? red : gray, "OVER");
        ImGui::TableNextColumn();
        ImGui::TextColored(gray, "(%04X)", 0x051E + i);
    }

    ImGui::TableNextRow();
    gui_debug_grid_label("PEAK");
    ImGui::TextColored(white, "$%02X", state->peak & 0x7F); ImGui::SameLine(0.0f, space);
    ImGui::TextColored((state->peak & 0x80) ? red : gray, "OVER");
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(051D)");

    ImGui::TableNextRow();
    gui_debug_grid_label("TRIGGER");
    ImGui::TextColored(white, "$%02X", state->threshold); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(state->input_flag ? yellow : gray, "INPUT"); ImGui::SameLine(0.0f, space);
    ImGui::TextColored((state->transfer_control & 0x20) ? green : gray, "IRQ");

    for (int i = 0; i < 2; i++)
    {
        s32 gain = audio->GetVolumeGain(0, 2 + i);

        ImGui::TableNextRow();
        gui_debug_grid_label(i == 0 ? "VOLUME L" : "VOLUME R");

        if (gain > 0)
            ImGui::TextColored(white, "%.1f dB", 20.0 * log10((double)gain / 32768.0));
        else
            ImGui::TextColored(gray, "MUTE");

        ImGui::TableNextColumn();
        ImGui::TextColored(gray, "(04E0)");
    }

    ImGui::EndTable();
}

static void draw_midi_card(MidiCard* card)
{
    MidiCard::MidiCard_State* state = card->GetState();
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float space = ImGui::CalcTextSize(" ").x;
    bool fitted = card->IsFitted();
    u8 outputs = fitted ? card->GetOutputRequests() : 0;
    u8 timers = fitted ? card->GetTimerRequests(emu_get_core()->GetScheduler()->GetClocks()) : 0;

    ImGui::TextColored(cyan, "CARD"); ImGui::Separator();

    if (!ImGui::BeginTable("##midi_card", 3, flags))
        return;

    setup_pcm16_columns();

    ImGui::TableNextRow();
    gui_debug_grid_label("DEVICE");
    ImGui::TextColored(fitted ? green : gray, "%s", fitted ? "FITTED" : "NOT FITTED");

    ImGui::TableNextRow();
    gui_debug_grid_label("FIFO");
    ImGui::TextColored((state->fifo_control & k_midi_card_fifo_enable) ? green : gray, "%s",
        (state->fifo_control & k_midi_card_fifo_enable) ? "ON" : "OFF");
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(0E53)");

    ImGui::TableNextRow();
    gui_debug_grid_label("OUTPUT IRQ");
    ImGui::TextColored(outputs != 0 ? yellow : gray, "IRQ%d", k_midi_card_output_irq); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(white, "MASK $%02X", state->output_mask);
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(0E70)");

    ImGui::TableNextRow();
    gui_debug_grid_label("INPUT IRQ");
    ImGui::TextColored(gray, "IRQ%d", k_midi_card_output_irq); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(white, "MASK $%02X", state->input_mask);
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(0E71)");

    ImGui::TableNextRow();
    gui_debug_grid_label("TIMER IRQ");
    ImGui::TextColored(timers != 0 ? yellow : gray, "IRQ%d", k_midi_card_timer_irq); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(white, "MASK $%02X", state->timer_mask);
    ImGui::TableNextColumn();
    ImGui::TextColored(gray, "(0E73)");

    ImGui::EndTable();
}

static void draw_midi_outputs(MidiCard* card)
{
    static const char* const k_steps[4] = { "MODE", "SYNC 1", "SYNC 2", "READY" };
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float character = ImGui::CalcTextSize("0").x;
    float space = ImGui::CalcTextSize(" ").x;

    if (!ImGui::BeginTable("##midi_outputs", 3, flags))
        return;

    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, character * 10);
    ImGui::TableSetupColumn("A (0E50)", ImGuiTableColumnFlags_WidthFixed, character * 12);
    ImGui::TableSetupColumn("B (0E54)", ImGuiTableColumnFlags_WidthFixed, character * 12);
    ImGui::TableHeadersRow();

    ImGui::TableNextRow();
    gui_debug_grid_label("STEP");

    for (int i = 0; i < MIDI_CARD_OUTPUTS; i++)
    {
        u8 step = card->GetUART(i)->GetState()->step;

        if (i > 0)
            ImGui::TableNextColumn();

        ImGui::TextColored(step == I8251::I8251_STEP_COMMAND ? white : gray, "%s", k_steps[step & 0x03]);
    }

    ImGui::TableNextRow();
    gui_debug_grid_label("MODE");

    for (int i = 0; i < MIDI_CARD_OUTPUTS; i++)
    {
        if (i > 0)
            ImGui::TableNextColumn();

        ImGui::TextColored(white, "$%02X", card->GetUART(i)->GetState()->mode);
    }

    ImGui::TableNextRow();
    gui_debug_grid_label("COMMAND");

    for (int i = 0; i < MIDI_CARD_OUTPUTS; i++)
    {
        u8 command = card->GetUART(i)->GetState()->command;

        if (i > 0)
            ImGui::TableNextColumn();

        ImGui::TextColored(white, "$%02X", command); ImGui::SameLine(0.0f, space);
        ImGui::TextColored((command & k_i8251_command_transmit) ? green : gray, "TXEN");
    }

    ImGui::TableNextRow();
    gui_debug_grid_label("STATUS");

    for (int i = 0; i < MIDI_CARD_OUTPUTS; i++)
    {
        u8 status = card->GetUART(i)->ReadStatus();

        if (i > 0)
            ImGui::TableNextColumn();

        ImGui::TextColored((status & k_i8251_status_tx_ready) ? green : gray, "READY"); ImGui::SameLine(0.0f, space);
        ImGui::TextColored((status & k_i8251_status_tx_empty) ? green : gray, "EMPTY");
    }

    ImGui::TableNextRow();
    gui_debug_grid_label("BYTES");

    for (int i = 0; i < MIDI_CARD_OUTPUTS; i++)
    {
        if (i > 0)
            ImGui::TableNextColumn();

        ImGui::TextColored(white, "%u", card->GetState()->bytes[i]);
    }

    ImGui::EndTable();
}

static void draw_midi_timer(MidiCard* card)
{
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float character = ImGui::CalcTextSize("0").x;
    float space = ImGui::CalcTextSize(" ").x;
    u64 tick = emu_get_core()->GetScheduler()->GetClocks() / k_midi_card_clock_divisor;
    I8253* timer = card->GetTimer();

    if (!ImGui::BeginTable("##midi_timer", 5, flags))
        return;

    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, character * 4);
    ImGui::TableSetupColumn("MODE", ImGuiTableColumnFlags_WidthFixed, character * 5);
    ImGui::TableSetupColumn("RELOAD", ImGuiTableColumnFlags_WidthFixed, character * 7);
    ImGui::TableSetupColumn("COUNT", ImGuiTableColumnFlags_WidthFixed, character * 7);
    ImGui::TableSetupColumn("OUTPUT", ImGuiTableColumnFlags_WidthFixed, character * 9);
    ImGui::TableHeadersRow();

    for (int i = 0; i < I8253_COUNTER_COUNT; i++)
    {
        const I8253::I8253_Counter& counter = timer->GetState()->counters[i];
        bool high = timer->PeekOutput(i, tick);

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextColored(violet, "%d", i);
        ImGui::TableNextColumn();
        ImGui::TextColored(counter.programmed ? white : gray, "%d", counter.mode);
        ImGui::TableNextColumn();
        ImGui::TextColored(counter.programmed ? white : gray, "$%04X", counter.reload);
        ImGui::TableNextColumn();
        ImGui::TextColored(counter.programmed ? white : gray, "$%04X", timer->PeekCount(i, tick));
        ImGui::TableNextColumn();
        ImGui::TextColored(high ? green : gray, "%s", high ? "HIGH" : "LOW "); ImGui::SameLine(0.0f, space);
        ImGui::TextColored((i < 2) && IS_SET_BIT(card->GetState()->timer_mask, i) ? green : gray, "IRQ");
    }

    ImGui::EndTable();
}

static void draw_midi_out(Audio* audio)
{
    static const char* const k_captures[3] = { "OFF", "ON", "SILENT" };
    static const char* const k_engines[GT_MIDI_ENGINE_COUNT] = { "NONE", "MT-32", "GENERAL MIDI" };
    MidiOut* midi = audio->GetMidiOut();
    const MidiOut::MidiOut_Stats* stats = midi->GetStats();
    const MidiOut::MidiOut_Synth& machine = midi->GetState()->machine;
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    float space = ImGui::CalcTextSize(" ").x;
    int detected = midi->GetDetected();
    MidiSynth::MidiSynth_Status status;
    audio->GetMidiSynth()->GetStatus(&status);

    if (!ImGui::BeginTable("##midi_out", 3, flags))
        return;

    setup_pcm16_columns();

    ImGui::TableNextRow();
    gui_debug_grid_label("CAPTURE");
    ImGui::TextColored(midi->GetCapture() == MidiOut::MIDI_OUT_CAPTURE_ON ? green : gray, "%s",
        k_captures[midi->GetCapture()]);

    ImGui::TableNextRow();
    gui_debug_grid_label("DETECTED");
    ImGui::TextColored(detected >= 0 ? white : gray, "%s", detected >= 0 ? k_midi_synths[detected].name : "NONE");

    ImGui::TableNextRow();
    gui_debug_grid_label("MESSAGES");
    ImGui::TextColored(white, "%u", stats->messages); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(stats->dropped > 0 ? red : gray, "DROPPED %u", stats->dropped);

    ImGui::TableNextRow();
    gui_debug_grid_label("SYSEX LOG");
    ImGui::TextColored(white, "%u", machine.log_size); ImGui::SameLine(0.0f, space);
    ImGui::TextColored(machine.log_full ? red : gray, "FULL");

    ImGui::TableNextRow();
    gui_debug_grid_label("SYNTH");
    ImGui::TextColored(status.engine != GT_MIDI_ENGINE_NONE ? green : gray, "%s", k_engines[status.engine]);

    ImGui::TableNextRow();
    gui_debug_grid_label("VOICES");
    ImGui::TextColored(status.engine != GT_MIDI_ENGINE_NONE ? white : gray, "%d / %d", status.voices, status.max_voices);

    ImGui::TableNextRow();
    gui_debug_grid_label("RENDER");
    ImGui::TextColored(status.engine != GT_MIDI_ENGINE_NONE ? white : gray, "%.2f ms", status.render_ms);

    ImGui::EndTable();
}

static void setup_control_columns(void)
{
    float character = ImGui::CalcTextSize("0").x;

    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 9);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 11);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 6);
}

// Fills the LBA and MSF columns, MSF counts the pregap for absolute positions
static void draw_position(u32 lba, u32 pregap, bool valid)
{
    if (!valid)
    {
        ImGui::TextColored(gray, "--");
        ImGui::TableNextColumn();
        ImGui::TextColored(gray, "--");
        return;
    }

    GT_CdRomMSF msf;
    LbaToMsf(lba + pregap, &msf);
    ImGui::TextColored(white, "%u", lba);
    ImGui::TableNextColumn();
    ImGui::TextColored(orange, "%02u:%02u:%02u", msf.minutes, msf.seconds, msf.frames);
}

// The value column spans the DMA table's base and current columns and the gap between them, 2 cell paddings
// without borders, so every port column starts where the DMA table's does
static void setup_pcm16_columns(void)
{
    float character = ImGui::CalcTextSize("0").x;
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 10);
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed,
        (character * 20) + (ImGui::GetStyle().CellPadding.x * 2.0f));
    ImGui::TableSetupColumn(NULL, ImGuiTableColumnFlags_WidthFixed, character * 6);
}

static void goto_physical(u32 address)
{
    GT_Debug_Memory_Address target = { };
    target.space = GT_DEBUG_MEMORY_PHYSICAL;
    target.address = address;
    target.segment_register = -1;
    gui_debug_memory_goto(target);
}

static void goto_pcm_ram(u32 offset)
{
    GT_Debug_Memory_Address target = { };
    target.space = GT_DEBUG_MEMORY_REGION;
    target.region = GT_DEBUG_REGION_PCM_RAM;
    target.address = offset;
    target.segment_register = -1;
    gui_debug_memory_goto(target);
}
