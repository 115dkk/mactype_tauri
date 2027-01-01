use super::super::{
    AdvancedProfile, IndividualSetting, ShadowSetting,
    bold_substitution::{canonical_pairs, parse_pair},
    document::validate_entry,
};
use crate::generated_settings::{
    INDIVIDUAL, LCD_FILTER_WEIGHT, PIXEL_LAYOUT, SETTINGS, SHADOW_ALPHA, SHADOW_COLOR,
    SHADOW_OFFSET, SettingDefinition, SettingValueType,
};
use std::collections::BTreeSet;

pub(super) struct RenderedSettingValue {
    pub(super) section: &'static str,
    pub(super) key: &'static str,
    pub(super) value: String,
}

pub(super) struct RenderedAdvancedProfile {
    pub(super) shadow: Option<String>,
    pub(super) lcd_filter_weight: Option<String>,
    pub(super) pixel_layout: Option<String>,
    pub(super) font_substitutes: Vec<String>,
    pub(super) font_substitute_bold_pairs: Vec<String>,
}

pub(super) fn render_setting_value(
    setting_id: &str,
    value: f64,
) -> Result<RenderedSettingValue, String> {
    let setting = schema(setting_id)?;
    if !value.is_finite() || value < setting.min || value > setting.max {
        return Err(format!(
            "{setting_id} must be between {} and {}",
            setting.min, setting.max
        ));
    }
    let value = if matches!(setting.value_type, SettingValueType::Integer) {
        if value.fract() != 0.0 {
            return Err(format!("{setting_id} requires an integer"));
        }
        format!("{}", value as i64)
    } else {
        render_float(value)
    };
    Ok(RenderedSettingValue {
        section: setting.section,
        key: setting.key,
        value,
    })
}

pub(super) fn render_advanced_profile(
    profile: AdvancedProfile,
    current_shadow: Option<&ShadowSetting>,
) -> Result<RenderedAdvancedProfile, String> {
    let AdvancedProfile {
        shadow,
        lcd_filter_weight,
        pixel_layout,
        font_substitutes,
        font_substitute_bold_pairs,
    } = profile;
    let shadow = shadow
        .filter(|value| Some(value) != current_shadow)
        .map(|value| render_shadow(value, current_shadow))
        .transpose()?;
    let lcd_filter_weight = lcd_filter_weight
        .as_deref()
        .map(|values| render_vector(values, LCD_FILTER_WEIGHT, "LCD filter weight"))
        .transpose()?;
    let pixel_layout = pixel_layout
        .as_deref()
        .map(|values| render_vector(values, PIXEL_LAYOUT, "pixel layout"))
        .transpose()?;
    let font_substitutes = normalize_list_entries(font_substitutes)?;
    validate_font_substitutions(&font_substitutes)?;
    let font_substitute_bold_pairs = normalize_list_entries(font_substitute_bold_pairs)?;
    validate_bold_pairs(&font_substitute_bold_pairs)?;
    let font_substitute_bold_pairs = canonical_pairs(&font_substitute_bold_pairs);
    Ok(RenderedAdvancedProfile {
        shadow,
        lcd_filter_weight,
        pixel_layout,
        font_substitutes,
        font_substitute_bold_pairs,
    })
}

pub(super) fn normalize_list_entries(entries: Vec<String>) -> Result<Vec<String>, String> {
    let mut normalized = Vec::new();
    let mut seen = BTreeSet::new();
    for entry in entries {
        let entry = entry.trim().to_owned();
        validate_entry(&entry, "list entry")?;
        if seen.insert(entry.to_lowercase()) {
            normalized.push(entry);
        }
    }
    Ok(normalized)
}

pub(super) fn validate_individuals(entries: &[IndividualSetting]) -> Result<(), String> {
    let mut seen = BTreeSet::new();
    for entry in entries {
        validate_entry(&entry.font_face, "font face")?;
        if entry.font_face.contains('=') {
            return Err("font face cannot contain '='".to_owned());
        }
        if !seen.insert(entry.font_face.to_lowercase()) {
            return Err(format!("duplicate font face: {}", entry.font_face));
        }
        if entry.values.len() != INDIVIDUAL.len() {
            return Err("individual font settings require exactly six values".to_owned());
        }
        for (index, value) in entry.values.iter().enumerate() {
            if let Some(value) = value {
                let (minimum, maximum) = INDIVIDUAL[index];
                if *value < minimum || *value > maximum {
                    return Err(format!(
                        "{} value {} must be between {minimum} and {maximum}",
                        entry.font_face,
                        index + 1
                    ));
                }
            }
        }
    }
    Ok(())
}

fn schema(setting_id: &str) -> Result<&'static SettingDefinition, String> {
    SETTINGS
        .iter()
        .find(|item| item.id == setting_id)
        .ok_or_else(|| format!("unknown setting id: {setting_id}"))
}

fn render_float(value: f64) -> String {
    let mut result = format!("{value:.6}");
    while result.contains('.') && result.ends_with('0') {
        result.pop();
    }
    if result.ends_with('.') {
        result.push('0');
    }
    result
}

fn render_vector(
    values: &[i32],
    (length, minimum, maximum): (usize, i32, i32),
    name: &str,
) -> Result<String, String> {
    if values.len() != length
        || values
            .iter()
            .any(|value| *value < minimum || *value > maximum)
    {
        return Err(format!(
            "{name} requires {length} values between {minimum} and {maximum}"
        ));
    }
    Ok(values
        .iter()
        .map(i32::to_string)
        .collect::<Vec<_>>()
        .join(","))
}

fn render_shadow(value: ShadowSetting, current: Option<&ShadowSetting>) -> Result<String, String> {
    // The editor commits one field at a time, so an offset a legacy profile
    // already holds must not block the correction of its neighbour.
    let accepted = |offset: i32, existing: Option<i32>| {
        SHADOW_OFFSET.contains(&offset) || existing == Some(offset)
    };
    if !accepted(value.offset_x, current.map(|shadow| shadow.offset_x))
        || !accepted(value.offset_y, current.map(|shadow| shadow.offset_y))
    {
        return Err("shadow offset is outside its supported range".to_owned());
    }
    if !SHADOW_ALPHA.contains(&value.dark_alpha)
        || !SHADOW_ALPHA.contains(&value.light_alpha)
        || !SHADOW_COLOR.contains(&value.dark_color)
        || !SHADOW_COLOR.contains(&value.light_color)
    {
        return Err("shadow alpha or color is outside its supported range".to_owned());
    }
    Ok(format!(
        "{},{},{},{:06X},{},{:06X}",
        value.offset_x,
        value.offset_y,
        value.dark_alpha,
        value.dark_color,
        value.light_alpha,
        value.light_color
    ))
}

fn validate_font_substitutions(entries: &[String]) -> Result<(), String> {
    for mapping in entries {
        let Some((source, replacement)) = mapping.split_once('=') else {
            return Err("font substitutions must use Source font=Replacement font".to_owned());
        };
        if source.trim().is_empty() || replacement.trim().is_empty() {
            return Err("font substitutions require both source and replacement fonts".to_owned());
        }
    }
    Ok(())
}

fn validate_bold_pairs(entries: &[String]) -> Result<(), String> {
    for pair in entries {
        let Some((family, bold)) = pair.split_once('=') else {
            return Err("bold substitution pairs must use Replacement font=Bold font".to_owned());
        };
        if family.trim().is_empty() || bold.trim().is_empty() {
            return Err("bold substitution pairs require both fonts".to_owned());
        }
        if parse_pair(pair).is_none() {
            return Err(
                "bold substitution pairs require both fonts and a bold font that differs from the replacement"
                    .to_owned(),
            );
        }
    }
    Ok(())
}
