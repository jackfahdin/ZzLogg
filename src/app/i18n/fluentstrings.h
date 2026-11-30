#pragma once

#include <QCoreApplication>

// Extraction-only catalog for the library widgets used by preferences.
// Keep their namespaced contexts when lupdate scans the application's src tree.
// ZzPureTools does not ship a standalone translation catalog for these widgets.
inline constexpr const char* FluentColorPickerStrings[] = {
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "红色" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "绿色" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "蓝色" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "透明度" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "十六进制颜色" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "颜色色板" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "当前颜色预览" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "色相" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "饱和度" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "明度" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "色相和饱和度色谱" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "方向键调整色相和饱和度，Shift 加快调整" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "颜色明暗色阶" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "颜色表示" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "色谱" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "色板" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "滑条" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPicker", "颜色编辑方式" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPickerButton", "选择颜色" ),
    QT_TRANSLATE_NOOP( "ZzFluentUI::ZzColorPickerButton", "颜色选择器" ),
};
