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

#include <QCoreApplication>
#include <algorithm>
#include <exception>
#include <memory>
#include <qregularexpression.h>
#include <string>
#include <variant>

#include "configuration.h"
#include "containers.h"
#include "log.h"
#include "regularexpressionpattern.h"
#include "uuid.h"

#include "booleanevaluator.h"
#include "regularexpression.h"
#include "qtregextranslationkeys.h"

namespace {
struct PatternSyntaxError { const char* source; };

klogg::vector<RegularExpressionPattern>
parseBooleanExpressions( QString& pattern, bool isCaseSensitive, bool isPlainText, bool isWholeWord )
{
    if ( !pattern.contains( '"' ) ) {
        throw PatternSyntaxError{ QT_TRANSLATE_NOOP( "RegularExpression", "Enclose each filter condition in straight double quotes, for example \"text\"." ) };
    }

    klogg::vector<RegularExpressionPattern> subPatterns;
    subPatterns.reserve( static_cast<size_t>( pattern.size() ) );

    const auto quoteIsEscaped = [&pattern](int index) {
        int backslashes = 0;
        while (index > 0 && pattern[--index] == QLatin1Char('\\')) ++backslashes;
        return backslashes % 2 != 0;
    };
    int currentIndex = 0;
    int leftQuote = -1;
    int rightQuote = -1;

    while ( currentIndex < pattern.size() ) {
        leftQuote = type_safe::narrow_cast<int>( pattern.indexOf( QChar( '"' ), currentIndex ) );
        if ( leftQuote < 0 ) {
            break;
        }

        currentIndex = leftQuote + 1;
        if ( quoteIsEscaped(leftQuote) ) {
            leftQuote = -1;
            continue;
        }

        while ( currentIndex < pattern.size() ) {
            rightQuote
                = type_safe::narrow_cast<int>( pattern.indexOf( QChar( '"' ), currentIndex ) );
            if ( rightQuote < 0 ) {
                break;
            }

            currentIndex = rightQuote + 1;
            if ( quoteIsEscaped(rightQuote) ) {
                rightQuote = -1;
                continue;
            }

            break;
        }

        if ( rightQuote < 0 ) {
            break;
        }

        const auto subPatternLength = rightQuote - leftQuote - 1;
        auto subPattern = pattern.mid( leftQuote + 1, subPatternLength );
        subPattern.replace( "\\\"", "\"" );

        subPatterns.emplace_back( subPattern, isCaseSensitive, false, false, isPlainText, isWholeWord );

        pattern.replace( leftQuote, subPatternLength + 2,
                         QString::fromStdString( subPatterns.back().id() ) );

        currentIndex = 0;
        leftQuote = -1;
        rightQuote = -1;
    }

    if ( pattern.contains( '"' ) ) {
        throw PatternSyntaxError{ QT_TRANSLATE_NOOP( "RegularExpression", "A filter condition has unmatched double quotes. Add the missing quote." ) };
    }

    pattern = pattern.toLower();
    // Quoted patterns are already replaced by identifiers, so literal ! inside
    // a search term stays intact. ExprTk requires the function spelling not(...).
    pattern.replace(QLatin1Char('!'), QStringLiteral("not"));
    LOG_INFO << "Parsed pattern: " << pattern;
    QRegularExpression finalPatternCheck( "^(and|nand|or|nor|xor|xnor|not|[ ()!|&]|p_[0-9]+)+$" );
    if ( !finalPatternCheck.match( pattern ).hasMatch() ) {
        throw PatternSyntaxError{ QT_TRANSLATE_NOOP( "RegularExpression", "Enclose every filter condition in straight double quotes. Check the quotes and logical operators." ) };
    }

    return subPatterns;
}

} // namespace

QString RegularExpressionPattern::effectivePattern() const
{
    auto expression = isPlainText ? QRegularExpression::escape( pattern ) : pattern;
    if ( !isWholeWord ) {
        return expression;
    }

    // PCRE start directives must remain before the boundary assertions.
    QString directives;
    if ( !isPlainText && expression.startsWith( QStringLiteral( "(*" ) ) ) {
        static const QRegularExpression prefix( QStringLiteral(
            R"(\A(?:\(\*(?:UTF|UCP|NO_AUTO_POSSESS|NO_DOTSTAR_ANCHOR|NO_JIT|NO_START_OPT|NOTEMPTY|NOTEMPTY_ATSTART|BSR_ANYCRLF|BSR_UNICODE|CR|LF|CRLF|ANYCRLF|ANY|NUL|LIMIT_(?:MATCH|DEPTH|HEAP|RECURSION)=\d+)\))+)" ) );
        directives = prefix.match( expression ).captured();
        expression.remove( 0, directives.size() );
    }
    const auto wrap = [&directives]( const QString& body ) {
        // Lookarounds also handle terms ending in punctuation, such as C++.
        return directives + QStringLiteral( "(?<!\\w)(?:%1)(?!\\w)" ).arg( body );
    };
    const auto wrapped = wrap( expression );
    // PCRE permits an unclosed \Q quote or an extended-mode comment at EOF.
    // Close those only when needed to keep our suffix outside the user's text.
    if ( !isPlainText && ( expression.contains( QStringLiteral( "\\Q" ) )
                          || expression.contains( QLatin1Char( '#' ) ) )
         && !QRegularExpression( wrapped ).isValid()
         && QRegularExpression( pattern ).isValid() ) {
        for ( const auto& suffix : { QStringLiteral( "\\E" ), QStringLiteral( "\n" ),
                                    QStringLiteral( "\\E\n" ), QStringLiteral( "\r\n" ),
                                    QStringLiteral( "\\E\r\n" ), QString( QChar::Null ) } ) {
            const auto candidate = wrap( expression + suffix );
            if ( QRegularExpression( candidate ).isValid() ) {
                return candidate;
            }
        }
    }
    return wrapped;
}

RegularExpression::RegularExpression( const RegularExpressionPattern& pattern )
    : isInverse_( pattern.isExclude )
    , isBooleanCombination_( pattern.isBoolean )
    , expression_( pattern.pattern )
{
    try {
        if ( pattern.isBoolean ) {
            subPatterns_ = parseBooleanExpressions( expression_, pattern.isCaseSensitive,
                                                    pattern.isPlainText, pattern.isWholeWord );

            BooleanExpressionEvaluator evaluator{ expression_.toStdString(), subPatterns_ };
            if ( !evaluator.isValid() ) {
                isValid_ = false;
                LOG_WARNING << "Invalid logical expression: " << evaluator.errorString();
                errorSource_ = QT_TRANSLATE_NOOP( "RegularExpression",
                    "Invalid logical expression. Check the operators and parentheses." );
                return;
            }
        }
        else {
            subPatterns_.emplace_back( pattern );
            expression_ = QString::fromStdString( subPatterns_.front().id() );
        }

        hsExpression_ = HsRegularExpression( subPatterns_ );
        isValid_ = hsExpression_.isValid();
        if ( !isValid_ ) {
            // Keep the regex itself so Qt can translate its diagnostic at display time.
            for ( const auto& subPattern : subPatterns_ ) {
                const auto regex = static_cast<QRegularExpression>( subPattern );
                if ( !regex.isValid() ) {
                    invalidRegex_ = regex;
                    break;
                }
            }
        }

    } catch ( const PatternSyntaxError& err ) {
        isValid_ = false;
        errorSource_ = err.source;
    } catch ( const std::exception& err ) {
        isValid_ = false;
        LOG_WARNING << "Expression compilation failed: " << err.what();
        errorSource_ = QT_TRANSLATE_NOOP( "RegularExpression", "Unable to compile the search expression." );
    }
}

bool RegularExpression::isValid() const
{
    return isValid_;
}

QString RegularExpression::errorString() const
{
    if ( isValid_ ) {
        return {};
    }
    if ( errorSource_ ) {
        return QCoreApplication::translate( "RegularExpression", errorSource_ );
    }
    return invalidRegex_.errorString();
}

std::unique_ptr<PatternMatcher> RegularExpression::createMatcher() const
{
    return std::make_unique<PatternMatcher>( *this );
}

namespace matching {

bool hasSingleMatch( std::string_view line, const MatcherVariant& matcher,
                     BooleanExpressionEvaluator* )
{
    const auto result
        = std::visit( [ &line ]( const auto& m ) { return m.match( line ); }, matcher );

    return !result.empty() && result[ 0 ] > 0;
}

bool hasCombinedMatch( std::string_view line, const MatcherVariant& matcher,
                       BooleanExpressionEvaluator* evaluator )
{
    auto result = std::visit( [ &line ]( const auto& m ) { return m.match( line ); }, matcher );
    return evaluator && evaluator->evaluate( result );
}

bool hasInverseSingleMatch( std::string_view line, const MatcherVariant& matcher,
                            BooleanExpressionEvaluator* evaluator )
{
    return !hasSingleMatch( line, matcher, evaluator );
}

bool hasInverseCombinedMatch( std::string_view line, const MatcherVariant& matcher,
                              BooleanExpressionEvaluator* evaluator )
{
    return !hasCombinedMatch( line, matcher, evaluator );
}

} // namespace matching

PatternMatcher::PatternMatcher( const RegularExpression& expression )
    : isInverse_( expression.isInverse_ )
    , isBooleanCombination_( expression.isBooleanCombination_ )
    , mainPatternId_( expression.subPatterns_.front().id() )
    , matcher_( expression.hsExpression_.createMatcher() )
{
    const auto& config = Configuration::get();
    const auto useHyperscanEngine = config.regexpEngine() == RegexpEngine::Hyperscan;
    if ( !useHyperscanEngine ) {
        matcher_ = DefaultRegularExpressionMatcher( expression.subPatterns_ );
    }

    if ( expression.isBooleanCombination_ ) {
        evaluator_ = std::make_unique<BooleanExpressionEvaluator>(
            expression.expression_.toStdString(), expression.subPatterns_ );
    }

    if ( !isBooleanCombination_ ) {
        hasMatchImpl_ = isInverse_ ? matching::hasInverseSingleMatch : matching::hasSingleMatch;
    }
    else {
        hasMatchImpl_ = isInverse_ ? matching::hasInverseCombinedMatch : matching::hasCombinedMatch;
    }
}

PatternMatcher::~PatternMatcher() = default;

bool PatternMatcher::hasMatch( std::string_view line ) const
{
    return hasMatchImpl_( line, matcher_, evaluator_.get() );
}

MultiRegularExpression::MultiRegularExpression(
    const klogg::vector<RegularExpressionPattern>& patterns )
    : patterns_( patterns )
{
    try {
        hsExpression_ = HsRegularExpression( patterns_ );
        isValid_ = hsExpression_.isValid();
        errorString_ = hsExpression_.errorString();

    } catch ( std::exception& err ) {
        isValid_ = false;
        errorString_ = err.what();
    }
}

std::unique_ptr<MultiPatternMatcher> MultiRegularExpression::createMatcher() const
{
    return std::make_unique<MultiPatternMatcher>( *this );
}

MultiPatternMatcher::MultiPatternMatcher( const MultiRegularExpression& expression )
    : matcher_( expression.hsExpression_.createMatcher() )
    , patterns_( expression.patterns_ )
{
}

MultiPatternMatcher::~MultiPatternMatcher() = default;

klogg::vector<std::pair<RegularExpressionPattern, bool>>
MultiPatternMatcher::match( std::string_view line ) const
{
    const auto result
        = std::visit( [ &line ]( const auto& m ) { return m.match( line ); }, matcher_ );

    klogg::vector<std::pair<RegularExpressionPattern, bool>> matchedPatterns;
    for ( size_t i = 0u; i < result.size(); ++i ) {
        matchedPatterns.emplace_back( patterns_[ i ], result[ i ] );
    }

    return matchedPatterns;
}
