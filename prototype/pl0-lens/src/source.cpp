#include "pl0/source.hpp"

#include <array>
#include <charconv>
#include <exception>
#include <utility>

namespace pl0 {
namespace {

enum class Kind { Identifier, Integer, Keyword, Punctuation, End };

struct Token {
    Kind kind;
    std::string_view text;
    Span source;
};

struct SourceError {
    Diagnostic diagnostic;
};

bool isLetter(char ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

bool isDigit(char ch) {
    return ch >= '0' && ch <= '9';
}

class Lexer {
public:
    explicit Lexer(std::string_view source) : source_(source) {}

    Token next() {
        skipTrivia();
        const auto start = cursor_;
        const Span position{line_, column_, 1};
        const char ch = peek();
        if (cursor_ == source_.size()) return {Kind::End, {}, {line_, column_, 0}};
        advance();
        Kind kind;
        if (isLetter(ch)) {
            while (isLetter(peek()) || isDigit(peek())) advance();
            const auto word = source_.substr(start, cursor_ - start);
            constexpr std::array<std::string_view, 15> keywords{
                "program", "const", "var", "procedure", "begin", "end", "if", "then",
                "else", "while", "do", "call", "read", "write", "odd"
            };
            kind = Kind::Identifier;
            for (const auto keyword : keywords) {
                if (word == keyword) kind = Kind::Keyword;
            }
        } else if (isDigit(ch)) {
            kind = Kind::Integer;
            while (isDigit(peek())) advance();
        } else if (std::string_view("+-*/=<>:;,()").find(ch) != std::string_view::npos) {
            kind = Kind::Punctuation;
            if ((ch == ':' && peek() == '=') ||
                (ch == '<' && (peek() == '=' || peek() == '>')) ||
                (ch == '>' && peek() == '=')) {
                advance();
            } else if (ch == ':') {
                throw SourceError{{"L01", Severity::Error, position, "expected '=' after ':'"}};
            }
        } else {
            throw SourceError{{"L01", Severity::Error, position, "invalid source character"}};
        }
        const auto length = cursor_ - start;
        return {kind, source_.substr(start, length), {position.line, position.column, static_cast<int>(length)}};
    }

private:
    std::string_view source_;
    std::size_t cursor_ = 0;
    int line_ = 1;
    int column_ = 1;

    char peek() const { return cursor_ < source_.size() ? source_[cursor_] : '\0'; }

    void advance() {
        const char ch = source_[cursor_++];
        if (ch == '\r' || (ch == '\n' && (cursor_ < 2 || source_[cursor_ - 2] != '\r'))) {
            ++line_;
            column_ = 1;
        } else if (ch != '\n') {
            ++column_;
        }
    }

    void skipTrivia() {
        for (;;) {
            const char ch = peek();
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                advance();
            } else if (ch == '{') {
                const Span opening{line_, column_, 1};
                advance();
                while (cursor_ < source_.size() && peek() != '}') advance();
                if (cursor_ == source_.size()) {
                    throw SourceError{{"L02", Severity::Error, opening, "unterminated comment"}};
                }
                advance();
            } else {
                return;
            }
        }
    }
};

class Parser {
public:
    explicit Parser(std::string_view source) : lexer_(source), token_(lexer_.next()) {}

    Translation parse() {
        expect("program");
        identifier();
        expect(";");
        const Span end = block();
        if (token_.kind != Kind::End) fail("expected end of file");
        return translator_.finish(end);
    }

private:
    Lexer lexer_;
    Token token_;
    Translator translator_;

    [[noreturn]] void fail(std::string message) const {
        throw SourceError{{"P01", Severity::Error, token_.source, std::move(message)}};
    }

    Token take() {
        const auto old = token_;
        token_ = lexer_.next();
        return old;
    }

    bool accept(std::string_view text) {
        if (token_.text != text) return false;
        take();
        return true;
    }

    Token expect(std::string_view text) {
        if (token_.text != text) fail("expected '" + std::string(text) + "'");
        return take();
    }

    Token identifier() {
        if (token_.kind != Kind::Identifier) fail("expected identifier");
        return take();
    }

    std::int32_t integer() {
        if (token_.kind != Kind::Integer) fail("expected decimal integer");
        const auto digits = token_.text;
        std::int32_t value{};
        const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), value);
        if (parsed.ec != std::errc{}) fail("integer literal out of range");
        take();
        return value;
    }

    Span block() {
        if (accept("const")) {
            do {
                const auto name = identifier();
                expect(":=");
                translator_.declareConstant(std::string(name.text), integer(), name.source);
            } while (accept(","));
        }
        if (accept("var")) {
            do {
                const auto name = identifier();
                translator_.declareVariable(std::string(name.text), name.source);
            } while (accept(","));
        }
        if (token_.text == "procedure") {
            do {
                procedure();
            } while (accept(";"));
        }
        translator_.beginBody(token_.source);
        return body();
    }

    void procedure() {
        expect("procedure");
        const auto name = identifier();
        expect("(");
        std::vector<Token> parameters;
        if (token_.text != ")") {
            do {
                parameters.push_back(identifier());
            } while (accept(","));
        }
        expect(")");
        expect(";");
        translator_.beginProcedure(std::string(name.text), name.source, parameters.size());
        for (const auto parameter : parameters) {
            translator_.declareParameter(std::string(parameter.text), parameter.source);
        }
        translator_.endProcedure(block());
    }

    Span body() {
        expect("begin");
        do {
            statement();
        } while (accept(";"));
        return expect("end").source;
    }

    void statement() {
        if (token_.kind == Kind::Identifier) {
            const auto target = identifier();
            expect(":=");
            translator_.assign(target.text, target.source, expression());
        } else if (token_.text == "if") {
            ifStatement();
        } else if (token_.text == "while") {
            whileStatement();
        } else if (accept("call")) {
            const auto name = identifier();
            std::vector<Operand> arguments;
            if (accept("(")) {
                do {
                    arguments.push_back(expression());
                } while (accept(","));
                expect(")");
            }
            translator_.call(name.text, name.source, arguments);
        } else if (accept("read")) {
            expect("(");
            do {
                const auto name = identifier();
                translator_.read(name.text, name.source);
            } while (accept(","));
            expect(")");
        } else if (accept("write")) {
            expect("(");
            do {
                const auto start = token_.source;
                auto value = expression();
                translator_.write(value, start);
            } while (accept(","));
            expect(")");
        } else if (token_.text == "begin") {
            body();
        } else {
            fail("expected statement");
        }
    }

    void ifStatement() {
        expect("if");
        const auto test = condition();
        expect("then");
        translator_.backpatch(test.whenTrue, translator_.nextQuad());
        statement();
        if (token_.text == "else") {
            const auto otherwise = take();
            const auto skipElse = translator_.jump(otherwise.source);
            translator_.backpatch(test.whenFalse, translator_.nextQuad());
            statement();
            translator_.backpatch(skipElse, translator_.nextQuad());
        } else {
            translator_.backpatch(test.whenFalse, translator_.nextQuad());
        }
    }

    void whileStatement() {
        const auto keyword = expect("while");
        const auto head = translator_.nextQuad();
        const auto test = condition();
        expect("do");
        translator_.backpatch(test.whenTrue, translator_.nextQuad());
        statement();
        translator_.backpatch(translator_.jump(keyword.source), head);
        translator_.backpatch(test.whenFalse, translator_.nextQuad());
    }

    Condition condition() {
        if (token_.text == "odd") {
            const auto op = take();
            return translator_.branch(QOp::Jodd, expression(), {}, op.source);
        }
        const auto left = expression();
        constexpr std::array comparisons{
            std::pair<std::string_view, QOp>{"<", QOp::Jlt},
            std::pair<std::string_view, QOp>{"<=", QOp::Jle},
            std::pair<std::string_view, QOp>{">", QOp::Jgt},
            std::pair<std::string_view, QOp>{">=", QOp::Jge},
            std::pair<std::string_view, QOp>{"=", QOp::Jeq},
            std::pair<std::string_view, QOp>{"<>", QOp::Jne}
        };
        for (const auto& [spelling, kind] : comparisons) {
            if (token_.text == spelling) {
                const auto op = take();
                return translator_.branch(kind, left, expression(), op.source);
            }
        }
        fail("expected comparison operator");
    }

    Operand expression() {
        Token sign{Kind::End, {}, {}};
        if (token_.text == "+" || token_.text == "-") sign = take();
        auto left = term();
        if (sign.text == "-") left = translator_.unaryMinus(left, sign.source);
        while (token_.text == "+" || token_.text == "-") {
            const auto op = take();
            left = translator_.binary(op.text == "+" ? QOp::Add : QOp::Sub, left, term(), op.source);
        }
        return left;
    }

    Operand term() {
        auto left = factor();
        while (token_.text == "*" || token_.text == "/") {
            const auto op = take();
            left = translator_.binary(op.text == "*" ? QOp::Mul : QOp::Div, left, factor(), op.source);
        }
        return left;
    }

    Operand factor() {
        if (token_.kind == Kind::Integer) return Operand::constant(integer());
        if (token_.kind == Kind::Identifier) {
            const auto name = identifier();
            return translator_.value(name.text, name.source);
        }
        if (accept("(")) {
            const auto result = expression();
            expect(")");
            return result;
        }
        fail("expected expression");
    }
};

}  // namespace

Translation compileSource(std::string_view source) {
    try {
        return Parser(source).parse();
    } catch (SourceError& error) {
        Translation failed;
        failed.diagnostics.push_back(std::move(error.diagnostic));
        return failed;
    }
}

}  // namespace pl0
