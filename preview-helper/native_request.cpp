#include "native_request.h"

#include "generated_native_preview.h"
#include "generated_settings.h"
#include "installation_check.h"
#include "json_document.h"

#include <Shlwapi.h>
#include <cmath>
#include <sstream>

namespace mactype {

std::wstring utf8_to_wide(const std::string& value) {
  if (value.empty()) return {};
  const int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                           static_cast<int>(value.size()), nullptr, 0);
  if (required <= 0) return {};
  std::wstring result(required, L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
                          result.data(), required) != required) {
    return {};
  }
  return result;
}

namespace {

std::optional<COLORREF> try_color(const std::string& value) {
  if (value.size() != 7 || value[0] != '#') return std::nullopt;
  unsigned int color{};
  std::istringstream input(value.substr(1));
  input >> std::hex >> color;
  if (!input || !input.eof()) return std::nullopt;
  return RGB((color >> 16U) & 0xFFU, (color >> 8U) & 0xFFU, color & 0xFFU);
}

bool read_profile(const JsonDocument& document, NativeRequest& pending, std::string& error) {
  const auto overrides_object = document.object("overrides");
  if (document.contains_root("profilePath")) {
    const auto profile = document.root_string("profilePath");
    if (!profile) {
      error = "profilePath must be a string";
      return false;
    }
    if (profile->empty()) {
      pending.profile_path.clear();
    } else {
      const std::wstring profile_path = full_path(utf8_to_wide(*profile));
      if (profile_path.empty() || !regular_file(profile_path) ||
          _wcsicmp(PathFindExtensionW(profile_path.c_str()), L".ini") != 0) {
        error = "profilePath is not an existing INI file";
        return false;
      }
      pending.profile_path = profile_path;
    }
  }
  if (document.contains_root("overrides")) {
    if (!overrides_object) {
      error = "overrides must be an object";
      return false;
    }
    pending.overrides.clear();
    for (const auto& setting : kSettings) {
      if (const auto value = overrides_object->json_number(setting.id)) {
        pending.overrides.emplace_back(setting.id, *value);
      }
    }
  }
  return true;
}

bool read_sample(const JsonDocument& document, NativeRequest& pending, std::string& error) {
  if (const auto mode = document.root_string("displayMode")) {
    if (*mode == "sample" || *mode == "default") pending.display_mode = DisplayMode::sample;
    else if (*mode == "ladder") pending.display_mode = DisplayMode::ladder;
    else if (*mode == "compare") pending.display_mode = DisplayMode::compare;
    else if (*mode == "listing") pending.display_mode = DisplayMode::listing;
    else {
      error = "displayMode is unsupported";
      return false;
    }
  }
  if (const auto value = document.root_string("text")) {
    pending.sample.text = utf8_to_wide(*value);
    if (pending.sample.text.size() > 4096) {
      error = "text exceeds 4096 UTF-16 units";
      return false;
    }
  }
  if (const auto value = document.root_string("listingText")) {
    pending.listing_text = utf8_to_wide(*value);
    if (pending.listing_text.size() > 4096) {
      error = "listingText exceeds 4096 UTF-16 units";
      return false;
    }
  }
  if (const auto value = document.root_string("fontFace")) pending.sample.font_face = utf8_to_wide(*value);
  const auto font_size_start = document.contains_root("fontSizePt");
  const auto font_size = document.root_number("fontSizePt");
  if (font_size_start && !font_size) {
    error = "fontSizePt must be a number";
    return false;
  }
  if (font_size) {
    if (*font_size < 4.0 || *font_size > 96.0) {
      error = "fontSizePt is outside the supported range";
      return false;
    }
    pending.sample.font_size_pt = static_cast<float>(*font_size);
  }
  const auto apply_boolean = [&](const char* key, bool& destination) {
    const auto start = document.contains_root(key);
    const auto value = document.root_bool(key);
    if (start && !value) {
      error = std::string{key} + " must be a boolean";
      return false;
    }
    if (value) destination = *value;
    return true;
  };
  if (!apply_boolean("bold", pending.sample.bold) ||
      !apply_boolean("italic", pending.sample.italic) ||
      !apply_boolean("topmost", pending.topmost)) {
    return false;
  }
  return true;
}

bool read_layout(const JsonDocument& document, NativeRequest& pending, std::string& error) {
  if (const auto value = document.root_string("theme")) {
    if (*value != "light" && *value != "dark") {
      error = "theme is unsupported";
      return false;
    }
    pending.dark_theme = *value == "dark";
  }
  const auto zoom_start = document.contains_root("zoom");
  const auto zoom = document.root_number("zoom");
  if (zoom_start && !zoom) {
    error = "zoom must be an integer";
    return false;
  }
  if (zoom) {
    if (*zoom != 1 && *zoom != 2 && *zoom != 4) {
      error = "zoom must be 1, 2, or 4";
      return false;
    }
    pending.zoom = static_cast<int>(*zoom);
  }
  const auto sizes_start = document.contains_root("sizes");
  const auto sizes_value = document.root_number_array("sizes");
  if (sizes_start && !sizes_value) {
    error = "sizes must be an array of integers";
    return false;
  }
  if (sizes_value) {
    if (sizes_value->empty() || sizes_value->size() > 16) {
      error = "sizes must contain between 1 and 16 values";
      return false;
    }
    std::vector<float> sizes;
    for (double size : *sizes_value) {
      if (size < 4 || size > 96 || std::trunc(size) != size) {
        error = "sizes contains an unsupported value";
        return false;
      }
      sizes.push_back(static_cast<float>(size));
    }
    pending.ladder_sizes = std::move(sizes);
  }
  return true;
}

bool read_chrome(const JsonDocument& document, NativeRequest& pending, std::string& error) {
  const auto chrome_object = document.object("chrome");
  if (chrome_object) {
    const auto skin = chrome_object->json_string("skin");
    if (!skin) {
      error = "chrome.skin is required";
      return false;
    }
    Skin parsed_skin{};
    if (*skin == "classic") parsed_skin = Skin::classic;
    else if (*skin == "fluent") parsed_skin = Skin::fluent;
    else if (*skin == "console") parsed_skin = Skin::console;
    else if (*skin == "cupertino") parsed_skin = Skin::cupertino;
    else {
      error = "chrome.skin is unsupported";
      return false;
    }
    NativeChrome chrome{};
    chrome.skin = parsed_skin;
    struct ColorBinding {
      const char* key;
      COLORREF Palette::*member;
    };
    constexpr ColorBinding color_bindings[] = {
        {"canvas", &Palette::canvas}, {"surface", &Palette::surface},
        {"surfaceSubtle", &Palette::hover}, {"border", &Palette::border},
        {"text", &Palette::text}, {"muted", &Palette::muted},
        {"accent", &Palette::accent}, {"onAccent", &Palette::on_accent},
    };
    for (const auto& binding : color_bindings) {
      const auto value = chrome_object->json_string(binding.key);
      if (!value) {
        error = std::string{"chrome."} + binding.key + " is required";
        return false;
      }
      const auto color = try_color(*value);
      if (!color) {
        error = std::string{"chrome."} + binding.key + " must be a #RRGGBB colour";
        return false;
      }
      chrome.palette.*(binding.member) = *color;
    }
    struct MetricBinding {
      const char* key;
      int NativeChrome::*member;
      int minimum;
      int maximum;
    };
    constexpr MetricBinding metric_bindings[] = {
        {"radius", &NativeChrome::radius, 0, 32},
        {"controlHeight", &NativeChrome::control_height, 20, 64},
        {"toolbarHeight", &NativeChrome::toolbar_height, 28, 96},
        {"statusHeight", &NativeChrome::status_height, 18, 64},
        {"canvasRadius", &NativeChrome::canvas_radius, 0, 32},
        {"canvasInset", &NativeChrome::canvas_inset, 0, 64},
    };
    for (const auto& binding : metric_bindings) {
      const auto value = chrome_object->json_number(binding.key);
      if (!value || *value != std::trunc(*value) ||
          *value < binding.minimum || *value > binding.maximum) {
        error = std::string{"chrome."} + binding.key + " is outside the supported range";
        return false;
      }
      chrome.*(binding.member) = static_cast<int>(*value);
    }
    const auto mono = chrome_object->json_bool("monoStatus");
    if (!mono) {
      error = "chrome.monoStatus must be a boolean";
      return false;
    }
    chrome.mono_status = *mono;
    pending.chrome = chrome;
  } else {
    pending.chrome.reset();
  }
  return true;
}

bool read_colors(const JsonDocument& document, NativeRequest& pending, std::string& error) {
  const auto foreground = document.root_string("foreground");
  const auto background = document.root_string("background");
  const bool colors_supplied = foreground.has_value() || background.has_value();
  const auto inverted_start = document.contains_root("inverted");
  const auto inverted = document.root_bool("inverted");
  if (inverted_start && !inverted) {
    error = "inverted must be a boolean";
    return false;
  }
  const bool desired_inverted = inverted.value_or(pending.inverted);
  if (colors_supplied && pending.inverted) {
    std::swap(pending.native_foreground, pending.native_background);
    pending.inverted = false;
  }
  if (foreground) {
    pending.native_foreground = parse_color(*foreground, pending.native_foreground);
  }
  if (background) {
    pending.native_background = parse_color(*background, pending.native_background);
  }
  if (desired_inverted != pending.inverted) {
    std::swap(pending.native_foreground, pending.native_background);
    pending.inverted = desired_inverted;
  }
  return true;
}

bool read_labels(const JsonDocument& document, NativeRequest& pending, std::string& error) {
  const auto labels_object = document.object("labels");
  for (const auto& binding : kNativeLabelBindings) {
    const auto value = labels_object ? labels_object->json_string(binding.key) : std::nullopt;
    if (!value) continue;
    if (value->size() > 256) {
      error = std::string{"label is too long: "} + binding.key;
      return false;
    }
    pending.labels.*(binding.member) = utf8_to_wide(*value);
  }
  return true;
}

}  // namespace

COLORREF parse_color(const std::string& value, COLORREF fallback) {
  return try_color(value).value_or(fallback);
}

std::optional<NativeRequest> parse_native_request(const std::string& json, NativeRequest pending,
                                                  std::string& error) {
  const auto document = JsonDocument::parse(json, error);
  if (!document || !read_profile(*document, pending, error) ||
      !read_sample(*document, pending, error) || !read_layout(*document, pending, error) ||
      !read_chrome(*document, pending, error) || !read_colors(*document, pending, error) ||
      !read_labels(*document, pending, error)) {
    return std::nullopt;
  }
  return pending;
}

}  // namespace mactype
