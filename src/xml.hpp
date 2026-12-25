// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <string>
#include <string_view>
#include <vector>

struct XmlNode {
    std::string name;
    int line = 0;
    std::string text;
    int textLine = 0;  // first line with something in it
    struct Attr {
        std::string name, value;
        int line = 0;
    };
    std::vector<Attr> attrs;
    std::vector<XmlNode> kids;

    // MSBuild does not care about case
    const Attr* attr(std::string_view name) const;
    bool is(std::string_view name) const;
};

struct XmlResult {
    XmlNode root;
    std::string error;
    int errorLine = 0;
};
XmlResult parseXml(const std::string& text);
