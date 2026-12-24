#include <eg/engine/StringExpression.hpp>

#include <charconv>
#include <cmath>

namespace eg {

namespace {

void SetStringError(StringExpressionError* error, std::string message, const std::size_t column)
{
    if (error != nullptr) {
        error->message = std::move(message);
        error->column = column;
    }
}

bool IsIdentifierStart(const char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

bool IsIdentifierChar(const char c)
{
    return IsIdentifierStart(c) || (c >= '0' && c <= '9');
}

struct Parser {
    std::string_view text;
    std::size_t pos = 0;
    const ExpressionContext& context;
    std::string_view sceneName;
    CompiledStringExpression result;
    StringExpressionError* error = nullptr;

    bool Fail(const std::string& message, const std::size_t at)
    {
        SetStringError(error, message, at + 1);
        return false;
    }

    void SkipWhitespace()
    {
        while (pos < text.size() &&
               (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\n' || text[pos] == '\r'))
            ++pos;
    }

    // Folds one term when its text is known now. Returns false on a parse
    // error; on success `folded`/`isFolded` say whether the term is constant.
    bool ParseTerm(CompiledStringExpression::Term& term, bool& isFolded, std::string& folded)
    {
        using Kind = CompiledStringExpression::Term::Kind;
        isFolded = false;
        SkipWhitespace();
        if (pos >= text.size())
            return Fail("Expected a string literal, SceneName() or ToString(...).", pos);
        if (text[pos] == '"') {
            ++pos;
            std::string literal;
            for (;;) {
                if (pos >= text.size())
                    return Fail("Unterminated string literal.", pos);
                const char c = text[pos++];
                if (c == '"')
                    break;
                if (c == '\\') {
                    if (pos >= text.size())
                        return Fail("Unterminated string literal.", pos);
                    const char escaped = text[pos++];
                    if (escaped != '"' && escaped != '\\')
                        return Fail("Only \\\" and \\\\ escapes are supported.", pos - 1);
                    literal.push_back(escaped);
                } else {
                    literal.push_back(c);
                }
            }
            term.kind = Kind::Literal;
            term.literal = std::move(literal);
            folded = term.literal;
            isFolded = true;
            return true;
        }
        if (!IsIdentifierStart(text[pos]))
            return Fail("Expected a string literal, SceneName() or ToString(...).", pos);
        const std::size_t nameBegin = pos;
        while (pos < text.size() && IsIdentifierChar(text[pos]))
            ++pos;
        const std::string_view name = text.substr(nameBegin, pos - nameBegin);
        if (name == "SceneName") {
            SkipWhitespace();
            if (pos >= text.size() || text[pos] != '(')
                return Fail("SceneName needs ().", pos);
            ++pos;
            SkipWhitespace();
            if (pos >= text.size() || text[pos] != ')')
                return Fail("SceneName takes no arguments.", pos);
            ++pos;
            term.kind = Kind::SceneName;
            folded = std::string(sceneName);
            isFolded = true;
            return true;
        }
        if (name == "ToString") {
            SkipWhitespace();
            if (pos >= text.size() || text[pos] != '(')
                return Fail("ToString needs (expression).", pos);
            ++pos;
            const std::size_t argBegin = pos;
            int depth = 1;
            bool inString = false;
            while (pos < text.size()) {
                const char c = text[pos];
                if (inString) {
                    if (c == '\\') {
                        pos += 2;
                        continue;
                    }
                    if (c == '"')
                        inString = false;
                    ++pos;
                    continue;
                }
                if (c == '"') {
                    inString = true;
                } else if (c == '(') {
                    ++depth;
                } else if (c == ')') {
                    --depth;
                    if (depth == 0)
                        break;
                }
                ++pos;
            }
            if (pos >= text.size())
                return Fail("ToString is missing its closing ).", argBegin);
            const std::string_view argument = text.substr(argBegin, pos - argBegin);
            ++pos; // past ')'
            CompiledExpression number;
            ExpressionError numberError;
            if (!CompileExpression(argument, context, number, &numberError))
                return Fail("ToString argument: " + numberError.message,
                            argBegin + (numberError.column > 0 ? numberError.column - 1 : 0));
            term.kind = Kind::Number;
            term.number = std::move(number);
            if (term.number.isConstant && std::isfinite(term.number.constantValue)) {
                folded = FormatStringNumber(term.number.constantValue);
                isFolded = true;
            }
            return true;
        }
        return Fail("Unknown string function '" + std::string(name) + "'.", nameBegin);
    }
};

} // namespace

std::string FormatStringNumber(const float value)
{
    char buffer[64]{};
    const auto converted = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (converted.ec == std::errc{})
        return std::string(buffer, converted.ptr);
    return {};
}

bool CompileStringExpression(const std::string_view text, const ExpressionContext& context,
                             const std::string_view sceneName, CompiledStringExpression& result,
                             StringExpressionError* error)
{
    Parser parser{text, 0, context, sceneName, {}, error};
    bool allFolded = true;
    std::string folded;
    for (;;) {
        CompiledStringExpression::Term term;
        bool isFolded = false;
        std::string termText;
        if (!parser.ParseTerm(term, isFolded, termText))
            return false;
        if (isFolded)
            folded += termText;
        else
            allFolded = false;
        parser.result.terms.push_back(std::move(term));
        parser.SkipWhitespace();
        if (parser.pos >= parser.text.size())
            break;
        if (parser.text[parser.pos] != '+') {
            SetStringError(error, "Expected '+' between string terms.", parser.pos + 1);
            return false;
        }
        ++parser.pos;
    }
    if (allFolded) {
        parser.result.isConstant = true;
        parser.result.constant = std::move(folded);
        parser.result.terms.clear();
    }
    result = std::move(parser.result);
    if (error != nullptr)
        error->message.clear();
    return true;
}

} // namespace eg
