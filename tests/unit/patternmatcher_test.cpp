/*
 * Copyright (C) 2021 Anton Filimonov and other contributors
 *
 * This file is part of klogg.
 *
 * klogg is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * klogg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with klogg.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <catch2/catch.hpp>

#include "regularexpression.h"
#include "booleansearchhighlighter.h"
#include <set>
#include <QElapsedTimer>
#include "highlightedmatch.h"
#include <QScopeGuard>
#include "configuration.h"

SCENARIO( "Pattern matcher in boolean mode", "[patternmatcher]" )
{
    std::string_view matchLine = "\"This\" is matching pattern";

    WHEN( "Using single pattern" )
    {
        RegularExpression expression(
            RegularExpressionPattern( "\"matching\"", false, false, true, true ) );
        const auto matcher = expression.createMatcher();
        REQUIRE( matcher->hasMatch( matchLine ) );
    }

    WHEN( "Using complex pattern" )
    {
        RegularExpression expression(
            RegularExpressionPattern( "\"not_match\" | \"match\"", false, false, true, true ) );
        const auto matcher = expression.createMatcher();
        REQUIRE( matcher->hasMatch( matchLine ) );
    }

    WHEN( "Using complex pattern with ()" )
    {
        RegularExpression expression( RegularExpressionPattern(
            "(\"not_match\" | \"match\") & !(\"pattern\")", false, false, true, false ) );
        const auto matcher = expression.createMatcher();
        REQUIRE_FALSE( matcher->hasMatch( matchLine ) );
    }

    WHEN( "Using pattern with escaped quotes" )
    {
        RegularExpression expression(
            RegularExpressionPattern( "\"\\\"This\\\"\"", false, false, true, false ) );
        const auto matcher = expression.createMatcher();
        REQUIRE( matcher->hasMatch( matchLine ) );
    }

    WHEN( "Using pattern with not matched quotes" )
    {
        RegularExpression expression(
            RegularExpressionPattern( "\"not_match\" | \"match", false, false, true, false ) );

        REQUIRE_FALSE( expression.isValid() );
    }
}

TEST_CASE("Combined conditions distinguish escaped quotes from escaped backslashes", "[patternmatcher]")
{
    struct Example { const char* query; const char* text; };
    const Example examples[] = {
        {R"("C:\\" or "ERROR")", R"(C:\)"},
        {R"("C:\\\\" or "ERROR")", R"(C:\\)"},
        {R"("say \"hello\"" or "ERROR")", "say \"hello\""},
    };
    for (const auto& example : examples) {
        INFO(example.query);
        RegularExpression expression(RegularExpressionPattern(example.query, true, false, true, false));
        REQUIRE(expression.isValid());
        REQUIRE(expression.createMatcher()->hasMatch(example.text));
        REQUIRE(expression.createMatcher()->hasMatch("ERROR"));
        REQUIRE_FALSE(expression.createMatcher()->hasMatch("nothing"));
    }
}

TEST_CASE("Combined highlight follows matching branches", "[patternmatcher][highlight]")
{
    struct Example { const char* expression; const char* line; std::set<std::string> highlights; };
    const Example examples[] = {
        {R"("alpha" and not("beta"))", "alpha", {"alpha"}},
        {R"("alpha" and not("beta"))", "alpha beta", {}},
        {R"("alpha" or "beta")", "alpha beta", {"alpha", "beta"}},
        {R"(("alpha" and "beta") or "gamma")", "alpha gamma", {"gamma"}},
        {R"(not("alpha"))", "beta", {}},
        {R"(not(not("alpha")))", "alpha", {"alpha"}},
        {R"(not("alpha" and not("beta")))", "alpha beta", {"beta"}},
        {R"("alpha" nand "beta")", "alpha", {}},
        {R"("alpha" nor "beta")", "gamma", {}},
        {R"("alpha" xor "beta")", "alpha", {"alpha"}},
        {R"("alpha" xor "beta")", "alpha beta", {}},
        {R"("alpha" xnor "beta")", "alpha beta", {"alpha", "beta"}},
        {R"("alpha" xnor "beta")", "gamma", {}},
        {R"("alpha" or "beta" and "gamma")", "alpha beta", {"alpha"}},
        {R"("alpha" AND NOT("beta"))", "ALPHA", {"alpha"}},
        {R"("alpha" & !("beta"))", "alpha", {"alpha"}},
        {R"("a.b" and not("beta"))", "a.b", {"a.b"}},
        {R"("a.b" and not("beta"))", "axb", {}},
        {R"("中文" or "beta")", "中文日志", {"中文"}},
        {R"("\"quoted\"" or "beta")", "\"quoted\"", {"\"quoted\""}},
    };
    for (const auto& example : examples) {
        INFO(example.expression);
        INFO(example.line);
        const RegularExpressionPattern pattern{example.expression, false, false, true, true};
        const RegularExpression expression{pattern};
        REQUIRE(expression.isValid());
        BooleanSearchHighlighter highlighter{pattern};
        std::set<std::string> actual;
        for (const auto index : highlighter.matchingPatternIndices(example.line))
            actual.insert(highlighter.patterns()[index].pattern.toStdString());
        REQUIRE(actual == example.highlights);
        if (!actual.empty()) REQUIRE(expression.createMatcher()->hasMatch(example.line));
    }
}

TEST_CASE("Combined highlight never paints a rejected line", "[patternmatcher][highlight]")
{
    for (const auto* first : {"and", "nand", "or", "nor", "xor", "xnor", "&", "|"}) {
        for (const auto* second : {"and", "nand", "or", "nor", "xor", "xnor", "&", "|"}) {
            const QString query = QString("\"alpha\" %1 \"beta\" %2 not(\"gamma\")").arg(first, second);
            INFO(query.toStdString());
            RegularExpressionPattern pattern{query, true, false, true, true};
            const RegularExpression expression{pattern};
            REQUIRE(expression.isValid());
            const auto matcher = expression.createMatcher();
            BooleanSearchHighlighter highlighter{pattern};
            for (unsigned mask = 0; mask < 8; ++mask) {
                const std::string line = std::string(mask & 1 ? "alpha " : "")
                    + (mask & 2 ? "beta " : "") + (mask & 4 ? "gamma" : "");
                INFO(line);
                const auto indices = highlighter.matchingPatternIndices(QString::fromStdString(line));
                if (!matcher->hasMatch(line)) REQUIRE(indices.empty());
                for (const auto index : indices) {
                    REQUIRE(index < highlighter.patterns().size());
                    REQUIRE(static_cast<QRegularExpression>(highlighter.patterns()[index])
                        .match(QString::fromStdString(line)).hasMatch());
                }
            }
        }
    }
}

TEST_CASE("Combined regex highlights respect regex and case options", "[patternmatcher][highlight]")
{
    const RegularExpressionPattern pattern{R"("ERR.R" and not("debug.*"))", true, false, true, false};
    BooleanSearchHighlighter highlighter{pattern};
    REQUIRE(highlighter.matchingPatternIndices("ERROR message").size() == 1);
    REQUIRE(highlighter.matchingPatternIndices("error message").empty());
    REQUIRE(highlighter.matchingPatternIndices("ERROR debug message").empty());
    BooleanSearchHighlighter invalid{RegularExpressionPattern{R"("alpha" and)", true, false, true, true}};
    REQUIRE(invalid.matchingPatternIndices("alpha").empty());
}

TEST_CASE("Symbolic not leaves literal exclamation marks intact", "[patternmatcher][highlight]")
{
    const RegularExpressionPattern pattern{R"("!alert" & !("debug!"))", true, false, true, true};
    const RegularExpression expression{pattern};
    REQUIRE(expression.isValid());
    const auto matcher = expression.createMatcher();
    REQUIRE(matcher->hasMatch("!alert"));
    REQUIRE_FALSE(matcher->hasMatch("!alert debug!"));
    BooleanSearchHighlighter highlighter{pattern};
    const auto indices = highlighter.matchingPatternIndices("!alert");
    REQUIRE(indices.size() == 1);
    REQUIRE(highlighter.patterns()[indices.front()].pattern == "!alert");
}


TEST_CASE("Whole-word matching respects boundaries in both engines", "[patternmatcher][wholeword]")
{
    auto& config = Configuration::get();
    const auto previous = config.regexpEngine();
    const auto restore = qScopeGuard([&] { config.setRegexpEnging(previous); });
    struct Example { const char* query; const char* line; bool plain; bool sensitive; bool match; };
    const Example examples[] = {
        {"ERROR", "ERROR", true, true, true},
        {"ERROR", "[ERROR]", true, true, true},
        {"ERROR", "MYERROR", true, true, false},
        {"ERROR", "ERROR_CODE", true, true, false},
        {"ERROR", "ERROR2", true, true, false},
        {"ERROR", "error", true, false, true},
        {"ERROR", "error", true, true, false},
        {"ERROR", "MYERROR ERROR", true, true, true},
        {"ERROR|WARN", "MYERROR WARNINGS", false, true, false},
        {"ERROR|WARN", "WARN", false, true, true},
        {"ERR.R", "[ERROR]", false, true, true},
        {"(*UCP)ERROR", "[ERROR]", false, true, true},
        {"(*UCP)ERROR", "MYERROR", false, true, false},
        {"(?x)ERROR # comment", "[ERROR]", false, true, true},
        {"(?x)ERROR # comment", "MYERROR", false, true, false},
        {"(*CR)(?x)ERROR # comment", "[ERROR]", false, true, true},
        {"(*CR)(?x)ERROR # comment", "MYERROR", false, true, false},
        {"(*CRLF)(?x)ERROR # comment", "[ERROR]", false, true, true},
        {"(*CRLF)(?x)ERROR # comment", "MYERROR", false, true, false},
        {"(*NUL)(?x)ERROR # comment", "[ERROR]", false, true, true},
        {"(*NUL)(?x)ERROR # comment", "MYERROR", false, true, false},
        {"\\QERROR", "[ERROR]", false, true, true},
        {"\\QERROR", "MYERROR", false, true, false},
        {"a.b", "axb", true, true, false},
        {"a.b", "[a.b]", true, true, true},
        {"C++", "C++", true, true, true},
        {"C++", "C++17", true, true, false},
        {"中文", "中文 日志", true, true, true},
        {"中文", "中文日志", true, true, false},
        {"ERROR", "中ERROR", true, true, false},
        {"café", "café!", true, true, true},
        {"café", "décafé", true, true, false},
    };
    for (auto engine : {RegexpEngine::QRegularExpression, RegexpEngine::Hyperscan}) {
        config.setRegexpEnging(engine);
        for (const auto& example : examples) {
            INFO(example.query);
            INFO(example.line);
            RegularExpressionPattern pattern{QString::fromUtf8(example.query), example.sensitive,
                                             false, false, example.plain};
            pattern.isWholeWord = true;
            const RegularExpression expression{pattern};
            REQUIRE(expression.isValid());
            REQUIRE(expression.createMatcher()->hasMatch(example.line) == example.match);
            const auto regex = static_cast<QRegularExpression>(pattern);
            REQUIRE(regex.match(QString::fromUtf8(example.line)).hasMatch() == example.match);
            pattern.isExclude = true;
            const RegularExpression inverse{pattern};
            REQUIRE(inverse.isValid());
            REQUIRE(inverse.createMatcher()->hasMatch(example.line) == !example.match);
        }
    }
}

TEST_CASE("Whole-word applies to each combined condition and its highlight", "[patternmatcher][wholeword]")
{
    for (bool plain : {true, false}) {
        RegularExpressionPattern pattern{R"("ERROR" and not("debug"))", true, false, true, plain};
        pattern.isWholeWord = true;
        const RegularExpression expression{pattern};
        REQUIRE(expression.isValid());
        const auto matcher = expression.createMatcher();
        REQUIRE(matcher->hasMatch("ERROR debugged"));
        REQUIRE_FALSE(matcher->hasMatch("MYERROR"));
        REQUIRE_FALSE(matcher->hasMatch("ERROR debug"));
        BooleanSearchHighlighter highlighter{pattern};
        REQUIRE(highlighter.matchingPatternIndices("MYERROR").empty());
        REQUIRE(highlighter.matchingPatternIndices("ERROR debug").empty());
        const auto indices = highlighter.matchingPatternIndices("MYERROR ERROR debugged");
        REQUIRE(indices.size() == 1);
        const auto regex = static_cast<QRegularExpression>(highlighter.patterns()[indices.front()]);
        const auto match = regex.match("MYERROR ERROR debugged");
        REQUIRE(match.capturedStart() == 8);
        REQUIRE(match.capturedLength() == 5);
    }
}

TEST_CASE("Search pattern identity includes all matching options", "[patternmatcher][wholeword]")
{
    const RegularExpressionPattern original{"ERROR", true, false, false, true};
    for (auto flag : {&RegularExpressionPattern::isCaseSensitive, &RegularExpressionPattern::isExclude,
                      &RegularExpressionPattern::isBoolean, &RegularExpressionPattern::isPlainText,
                      &RegularExpressionPattern::isWholeWord}) {
        auto changed = original;
        changed.*flag = !(changed.*flag);
        REQUIRE_FALSE(original == changed);
        REQUIRE_FALSE(changed == original);
    }
}

TEST_CASE("Dense highlights merge within an interactive budget", "[highlight-ranges]")
{
    klogg::vector<HighlightedMatch> input;
    for (int i = 0; i < 160000; ++i)
        input.emplace_back(LineColumn{i}, 1_length, Qt::black, Qt::yellow);
    HighlightedMatchRanges ranges;
    QElapsedTimer timer; timer.start();
    ranges.addMatches(input);
    const auto elapsed = timer.elapsed();
    REQUIRE(ranges.matches().size() == input.size());
    INFO(elapsed);
    REQUIRE(elapsed < 2000);
}
TEST_CASE("Batch highlights retain last overlay priority", "[highlight-ranges]")
{
    for (bool reverse : {false, true}) {
        HighlightedMatchRanges ranges({{0_lcol, 20_length, Qt::black, Qt::red}});
        klogg::vector<HighlightedMatch> overlay{
            {2_lcol, 3_length, Qt::white, Qt::green},
            {7_lcol, 5_length, Qt::white, Qt::blue},
            {15_lcol, 10_length, Qt::white, Qt::yellow}};
        if (reverse) std::reverse(overlay.begin(), overlay.end());
        ranges.addMatches(overlay);
        for (int column = 0; column < 25; ++column) {
            QColor expected = column < 20 ? QColor(Qt::red) : QColor();
            if (column >= 2 && column < 5) expected = Qt::green;
            if (column >= 7 && column < 12) expected = Qt::blue;
            if (column >= 15) expected = Qt::yellow;
            int count = 0;
            for (const auto& match : ranges.matches()) {
                if (match.startColumn().get() <= column && match.endColumn().get() >= column) {
                    REQUIRE(match.backColor() == expected);
                    ++count;
                }
            }
            REQUIRE(count == 1);
        }
    }
}
