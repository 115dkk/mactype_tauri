#pragma once

#include <Windows.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mactype {

enum class DisplayMode { sample, ladder, compare, listing };
enum class Skin { classic, fluent, console, cupertino };

struct SampleState {
  std::wstring text;
  std::wstring font_face;
  float font_size_pt;
  bool bold;
  bool italic;
  bool operator==(const SampleState&) const = default;
};

struct Palette {
  COLORREF canvas;
  COLORREF surface;
  COLORREF hover;
  COLORREF border;
  COLORREF text;
  COLORREF muted;
  COLORREF accent;
  COLORREF on_accent;
  bool operator==(const Palette&) const = default;
};

struct NativeChrome {
  Skin skin;
  Palette palette;
  int radius;
  int control_height;
  int toolbar_height;
  int status_height;
  int canvas_radius;
  int canvas_inset;
  bool mono_status;
  bool operator==(const NativeChrome&) const = default;
};

struct NativePreviewLabels {
  std::wstring title;
  std::wstring font_face;
  std::wstring font_size;
  std::wstring bold;
  std::wstring italic;
  std::wstring mode_sample;
  std::wstring mode_ladder;
  std::wstring mode_compare;
  std::wstring mode_listing;
  std::wstring invert;
  std::wstring loupe;
  std::wstring zoom;
  std::wstring topmost;
  std::wstring edit_text;
  std::wstring save_png;
  std::wstring copy;
  std::wstring compare_mactype;
  std::wstring compare_windows;
  std::wstring compare_unavailable;
  std::wstring engine_mactype;
  std::wstring core_version;
  std::wstring png_filter;
  std::wstring saved;
  std::wstring copied;
  bool operator==(const NativePreviewLabels&) const = default;
};

struct NativeRequest {
  DisplayMode display_mode;
  SampleState sample;
  std::wstring listing_text;
  bool topmost;
  bool dark_theme;
  int zoom;
  std::vector<float> ladder_sizes;
  COLORREF native_foreground;
  COLORREF native_background;
  bool inverted;
  NativePreviewLabels labels;
  std::optional<NativeChrome> chrome;
  std::wstring profile_path;
  std::vector<std::pair<std::string, double>> overrides;
};

std::optional<NativeRequest> parse_native_request(const std::string& json, NativeRequest pending,
                                                  std::string& error);
std::wstring utf8_to_wide(const std::string& value);
COLORREF parse_color(const std::string& value, COLORREF fallback);

}  // namespace mactype
