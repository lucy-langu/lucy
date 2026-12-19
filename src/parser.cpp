#include "lucy/stack_guard.hpp"
#include <algorithm>
#include <cmath>
#include "lucy/parser.hpp"
#include <sstream>
#include <limits>
#include <stdexcept>
using namespace lucy;

static bool is_name_token(lucy::TokenType type)
{
    switch (type)
    {
    case lucy::TokenType::Identifier:
    case lucy::TokenType::Foreach:
    case lucy::TokenType::New:
    case lucy::TokenType::Catch:
    case lucy::TokenType::Finally:
    case lucy::TokenType::Lambda:
    case lucy::TokenType::Default:
    case lucy::TokenType::Case:
    case lucy::TokenType::Do:
        return true;
    default:
        return false;
    }
}

bool Parser::check(lucy::TokenType t) const { return tokens_[current_].type == t; }
bool Parser::match(std::initializer_list<lucy::TokenType> ts)
{
    for (auto t : ts)
        if (check(t))
        {
            advance();
            return true;
        }
    return false;
}
Token Parser::advance()
{
    if (!check(lucy::TokenType::EndOfFile))
        ++current_;
    return previous();
}
Token Parser::peek() const { return tokens_[current_]; }
Token Parser::previous() const { return tokens_[current_ - 1]; }
Token Parser::consume(lucy::TokenType t, const std::string &m)
{
    if (check(t))
        return advance();
    std::ostringstream o;
    o << "SyntaxError: " << m << "; found " << (peek().lexeme.empty() ? "end of input" : "'" + peek().lexeme + "'") << " at line " << peek().line << ", column " << peek().column;
    throw std::runtime_error(o.str());
}
void Parser::skip_newlines()
{
    while (match({lucy::TokenType::Newline, lucy::TokenType::Semicolon}))
    {
    }
}

// Newlines inside a delimited expression are formatting, not statement boundaries.
// Semicolons intentionally remain significant inside groups.
void Parser::skip_group_newlines()
{
    while (match({lucy::TokenType::Newline}))
    {
    }
}

std::vector<StmtPtr> Parser::parse()
{
    std::vector<StmtPtr> out;
    skip_newlines();
    while (!check(lucy::TokenType::EndOfFile))
    {
        out.push_back(statement());
        skip_newlines();
    }
    return out;
}

ExprPtr Parser::parse_expression_only()
{
    skip_newlines();
    ExprPtr result = expression();
    skip_newlines();
    if (!check(lucy::TokenType::EndOfFile))
        throw std::runtime_error("SyntaxError: unexpected token after interpolation expression");
    return result;
}
StmtPtr Parser::block_until(std::initializer_list<lucy::TokenType> stop)
{
    std::vector<StmtPtr> out;
    skip_newlines();
    while (!check(lucy::TokenType::EndOfFile))
    {
        bool done = false;
        for (auto t : stop)
            if (check(t))
                done = true;
        if (done)
            break;
        out.push_back(statement());
        skip_newlines();
    }
    return std::make_shared<Block>(std::move(out));
}

StmtPtr Parser::statement()
{
    lucy::check_stack();

    const Token start = peek();
    auto result = statement_impl();
    if (result) result->location = {start.line, start.column};
    return result;
}

StmtPtr Parser::statement_impl()
{
    // `help topic` is syntax sugar for the Lucy-level REPL help function.
    // The documentation itself lives in stdlib/repl.lucy, not in the runtime.
    if (check(lucy::TokenType::Identifier) && peek().lexeme == "help")
    {
        advance();
        if (check(lucy::TokenType::Newline) || check(lucy::TokenType::Semicolon) || check(lucy::TokenType::EndOfFile))
        {
            return std::make_shared<ExprStmt>(std::make_shared<Variable>("help"));
        }
        if (check(lucy::TokenType::String))
        {
            auto topic = std::make_shared<Literal>(advance().lexeme);
            return std::make_shared<ExprStmt>(std::make_shared<Call>(
                std::make_shared<Variable>("help"),
                std::vector<CallArg>{CallArg("", topic)}));
        }
        if (is_name_token(peek().type))
        {
            std::string q = advance().lexeme;
            while (match({lucy::TokenType::Dot}))
                q += "." + consume(lucy::TokenType::Identifier, "expected help member").lexeme;
            return std::make_shared<ExprStmt>(std::make_shared<Call>(
                std::make_shared<Variable>("help"),
                std::vector<CallArg>{CallArg("", std::make_shared<Literal>(q))}));
        }
        throw std::runtime_error("SyntaxError: expected help topic");
    }
    if (match({lucy::TokenType::If}))
        return if_statement();
    if (match({lucy::TokenType::Unless}))
        return unless_statement();
    if (match({lucy::TokenType::While}))
        return while_statement();
    if (match({lucy::TokenType::Do}))
        return do_while_statement();
    if (match({lucy::TokenType::For}))
        return for_statement();
    if (match({lucy::TokenType::Foreach}))
        return foreach_statement();
    if (match({lucy::TokenType::Loop}))
        return loop_statement();
    if (match({lucy::TokenType::Switch}))
        return switch_statement();
    if (match({lucy::TokenType::Function, lucy::TokenType::Def, lucy::TokenType::Func}))
        return function_statement();
    if (match({lucy::TokenType::Class}))
        return class_statement();
    if (match({lucy::TokenType::Struct}))
        return struct_statement();
    if (match({lucy::TokenType::Try}))
        return try_statement();
    if (match({lucy::TokenType::Throw}))
        return std::make_shared<ThrowStmt>(expression());
    if (match({lucy::TokenType::Return}))
    {
        if (check(lucy::TokenType::Newline) || check(lucy::TokenType::Semicolon) || check(lucy::TokenType::EndOfFile))
            return std::make_shared<ReturnStmt>(nullptr);
        return std::make_shared<ReturnStmt>(expression());
    }
    if (match({lucy::TokenType::Import}))
        return import_statement();
    if (match({lucy::TokenType::From}))
    {
        std::string m = consume(lucy::TokenType::Identifier, "expected module name after 'from'").lexeme;
        while (match({lucy::TokenType::Dot}))
            m += "." + consume(lucy::TokenType::Identifier, "expected module component").lexeme;
        consume(lucy::TokenType::Import, "expected 'import' after module name");
        std::vector<std::string> n;
        do
            n.push_back(consume(lucy::TokenType::Identifier, "expected imported name").lexeme);
        while (match({lucy::TokenType::Comma}));
        return std::make_shared<ImportStmt>(m, n, true);
    }
    if (match({lucy::TokenType::Break}))
        return std::make_shared<BreakStmt>();
    if (match({lucy::TokenType::Continue}))
        return std::make_shared<ContinueStmt>();
    bool c = false, g = false, declared = false;
    if (match({lucy::TokenType::Const, lucy::TokenType::Let}))
    { c = true; declared = true; }
    else if (match({lucy::TokenType::Global}))
    { g = true; declared = true; }
    else if (match({lucy::TokenType::Var}))
    { c = false; declared = true; }
    if (declared)
    {
        auto n = consume(lucy::TokenType::Identifier, "expected variable name").lexeme;
        // Optional Swift-style type annotation: let name: Type = value
        std::string type_name;
        if (match({lucy::TokenType::Colon}))
        {
            if (!is_name_token(peek().type))
                throw std::runtime_error("SyntaxError: expected type name after ':'");
            type_name = advance().lexeme;
        }
        if (!match({lucy::TokenType::Equal}))
            return std::make_shared<VarDecl>(n, nullptr, c, g, type_name);
        return std::make_shared<VarDecl>(n, expression(), c, g, type_name);
    }

    if (check(lucy::TokenType::Identifier) || check(lucy::TokenType::Self) || check(lucy::TokenType::LeftBracket))
    {
        size_t save = current_;
        auto left = expression();
        if (assignment(peek().type))
        {
            auto op = advance();
            return std::make_shared<Assign>(left, op, expression());
        }
        current_ = save;
    }
    return std::make_shared<ExprStmt>(expression());
}

bool Parser::command_style_possible() const
{
    lucy::TokenType t = peek().type;
    return t == lucy::TokenType::String || t == lucy::TokenType::Integer || t == lucy::TokenType::Number || t == lucy::TokenType::True || t == lucy::TokenType::False || t == lucy::TokenType::Nil || t == lucy::TokenType::Identifier || t == lucy::TokenType::LeftBracket || t == lucy::TokenType::LeftParen || t == lucy::TokenType::Backtick || t == lucy::TokenType::Not;
}
bool Parser::assignment(lucy::TokenType t) const
{
    switch (t)
    {
    case lucy::TokenType::Equal:
    case lucy::TokenType::PlusEqual:
    case lucy::TokenType::MinusEqual:
    case lucy::TokenType::StarEqual:
    case lucy::TokenType::SlashEqual:
    case lucy::TokenType::PercentEqual:
    case lucy::TokenType::PowerEqual:
    case lucy::TokenType::BitAndEqual:
    case lucy::TokenType::BitOrEqual:
    case lucy::TokenType::BitXorEqual:
    case lucy::TokenType::ShiftLeftEqual:
    case lucy::TokenType::ShiftRightEqual:
        return true;
    default:
        return false;
    }
}

StmtPtr Parser::braced_block()
{
    skip_newlines();
    consume(lucy::TokenType::LeftBrace, "expected '{' to start block");
    skip_newlines();
    std::vector<StmtPtr> out;
    while (!check(lucy::TokenType::RightBrace) && !check(lucy::TokenType::EndOfFile))
    {
        out.push_back(statement());
        skip_newlines();
    }
    consume(lucy::TokenType::RightBrace, "expected '}' to close block");
    return std::make_shared<Block>(std::move(out));
}

StmtPtr Parser::if_statement()
{
    auto c = expression();
    skip_newlines();
    auto t = braced_block();
    std::vector<std::pair<ExprPtr, StmtPtr>> ei;
    StmtPtr eb = nullptr;
    skip_newlines();
    while (match({lucy::TokenType::Else}))
    {
        skip_newlines();
        if (match({lucy::TokenType::If}))
        {
            auto ec = expression();
            skip_newlines();
            ei.push_back({ec, braced_block()});
        }
        else
        {
            eb = braced_block();
            break;
        }
        skip_newlines();
    }
    return std::make_shared<IfStmt>(c, t, std::move(ei), eb);
}

StmtPtr Parser::unless_statement()
{
    // A compact negative conditional: unless condition { ... }
    auto c = expression();
    skip_newlines();
    auto t = braced_block();
    std::vector<std::pair<ExprPtr, StmtPtr>> ei;
    StmtPtr eb = nullptr;
    skip_newlines();
    if (match({lucy::TokenType::Else}))
    {
        skip_newlines();
        if (match({lucy::TokenType::If}))
        {
            auto ec = expression();
            skip_newlines();
            ei.push_back({ec, braced_block()});
        }
        else
            eb = braced_block();
    }
    Token op{lucy::TokenType::Not, "!", 1, 1};
    return std::make_shared<IfStmt>(std::make_shared<Unary>(op, c), t, std::move(ei), eb);
}

StmtPtr Parser::while_statement()
{
    auto c = expression();
    skip_newlines();
    auto b = braced_block();
    return std::make_shared<WhileStmt>(c, b);
}

StmtPtr Parser::do_while_statement()
{
    // Swift-style: repeat { ... } while condition
    auto b = braced_block();
    skip_newlines();
    consume(lucy::TokenType::While, "expected 'while' after repeat block");
    auto c = expression();
    return std::make_shared<DoWhileStmt>(b, c);
}

StmtPtr Parser::switch_statement()
{
    auto v = expression();
    skip_newlines();
    consume(lucy::TokenType::LeftBrace, "expected '{' after switch expression");
    skip_newlines();
    std::vector<std::pair<ExprPtr, StmtPtr>> cases;
    StmtPtr def = nullptr;
    while (!check(lucy::TokenType::RightBrace) && !check(lucy::TokenType::EndOfFile))
    {
        if (match({lucy::TokenType::Case}))
        {
            auto cv = expression();
            skip_newlines();
            consume(lucy::TokenType::Colon, "expected ':' after case value");
            skip_newlines();
            std::vector<StmtPtr> body;
            while (!check(lucy::TokenType::Case) && !check(lucy::TokenType::Default) && !check(lucy::TokenType::RightBrace) && !check(lucy::TokenType::EndOfFile))
            {
                body.push_back(statement());
                skip_newlines();
            }
            cases.push_back({cv, std::make_shared<Block>(std::move(body))});
        }
        else if (match({lucy::TokenType::Default}))
        {
            skip_newlines();
            consume(lucy::TokenType::Colon, "expected ':' after default");
            skip_newlines();
            std::vector<StmtPtr> body;
            while (!check(lucy::TokenType::Case) && !check(lucy::TokenType::Default) && !check(lucy::TokenType::RightBrace) && !check(lucy::TokenType::EndOfFile))
            {
                body.push_back(statement());
                skip_newlines();
            }
            def = std::make_shared<Block>(std::move(body));
        }
        else
            throw std::runtime_error("SyntaxError: expected 'case' or 'default' in switch");
        skip_newlines();
    }
    consume(lucy::TokenType::RightBrace, "expected '}' to close switch");
    return std::make_shared<SwitchStmt>(v, std::move(cases), def);
}

StmtPtr Parser::for_statement()
{
    auto n = consume(lucy::TokenType::Identifier, "expected loop variable after 'for'").lexeme;
    std::string index_name;
    if (match({lucy::TokenType::Comma}))
        index_name = consume(lucy::TokenType::Identifier, "expected index variable after ','").lexeme;
    consume(lucy::TokenType::In, "expected 'in' after for variable");
    auto it = expression();
    skip_newlines();
    auto b = braced_block();
    return std::make_shared<ForStmt>(n, it, b, index_name);
}

StmtPtr Parser::foreach_statement()
{
    auto n = consume(lucy::TokenType::Identifier, "expected loop variable after 'foreach'").lexeme;
    std::string index_name;
    if (match({lucy::TokenType::Comma}))
        index_name = consume(lucy::TokenType::Identifier, "expected index variable after ','").lexeme;
    consume(lucy::TokenType::In, "expected 'in' after foreach variable");
    auto it = expression();
    skip_newlines();
    auto b = braced_block();
    return std::make_shared<ForStmt>(n, it, b, index_name);
}

StmtPtr Parser::loop_statement()
{
    auto b = braced_block();
    return std::make_shared<LoopStmt>(b);
}

StmtPtr Parser::function_statement()
{
    if (!is_name_token(peek().type))
        throw std::runtime_error("SyntaxError: expected function name; found '" + peek().lexeme + "'");
    auto n = advance().lexeme;
    std::vector<Parameter> params;
    bool default_seen = false;
    auto parse_param = [&]()
    {
        bool variadic = match({lucy::TokenType::Star});
        std::string name;
        if (!is_name_token(peek().type))
            throw std::runtime_error("SyntaxError: expected parameter name; found '" + peek().lexeme + "'");
        name = advance().lexeme;
        std::string type_name;
        if (match({lucy::TokenType::Colon}))
        {
            if (!is_name_token(peek().type) && !check(lucy::TokenType::Identifier))
                throw std::runtime_error("SyntaxError: expected parameter type after ':'");
            type_name = advance().lexeme;
        }
        ExprPtr def = nullptr;
        if (match({lucy::TokenType::Equal}))
        {
            if (variadic)
                throw std::runtime_error("SyntaxError: variadic parameter cannot have a default value");
            default_seen = true;
            def = expression();
        }
        else if (default_seen && !variadic)
            throw std::runtime_error("SyntaxError: required parameter '" + name + "' cannot follow a parameter with a default value");
        return Parameter(name, def, variadic, type_name);
    };
    consume(lucy::TokenType::LeftParen, "expected '(' after function name");
    skip_group_newlines();
    if (!check(lucy::TokenType::RightParen))
    {
        do
        {
            skip_group_newlines();
            params.push_back(parse_param());
            if (params.back().variadic && check(lucy::TokenType::Comma))
                throw std::runtime_error("SyntaxError: variadic parameter must be last");
            skip_group_newlines();
        } while (match({lucy::TokenType::Comma}));
    }
    skip_group_newlines();
    consume(lucy::TokenType::RightParen, "expected ')' after parameters");
    std::string return_type;
    if (match({lucy::TokenType::Minus}))
    {
        consume(lucy::TokenType::Greater, "expected '>' in return type annotation");
        if (!is_name_token(peek().type))
            throw std::runtime_error("SyntaxError: expected return type after '->'");
        return_type = advance().lexeme;
    }
    skip_newlines();
    auto b = braced_block();
    return std::make_shared<FunctionStmt>(n, std::move(params), b, return_type);
}

StmtPtr Parser::class_statement()
{
    auto n = consume(lucy::TokenType::Identifier, "expected class name").lexeme;
    std::string base;
    if (match({lucy::TokenType::Less}))
        base = consume(lucy::TokenType::Identifier, "expected base class name after '<'").lexeme;
    skip_newlines();
    consume(lucy::TokenType::LeftBrace, "expected '{' after class name");
    skip_newlines();
    std::vector<std::shared_ptr<FunctionStmt>> m;
    while (!check(lucy::TokenType::RightBrace) && !check(lucy::TokenType::EndOfFile))
    {
        bool is_static = false;
        std::string visibility = "public";
        bool modifier_seen = true;
        while (modifier_seen && check(lucy::TokenType::Identifier)) {
            modifier_seen = false;
            const std::string modifier = peek().lexeme;
            if (modifier == "static") { advance(); if (is_static) throw std::runtime_error("SyntaxError: duplicate static modifier"); is_static = true; modifier_seen = true; }
            else if (modifier == "private") { advance(); visibility = "private"; modifier_seen = true; }
            else if (modifier == "protected") { advance(); visibility = "protected"; modifier_seen = true; }
            else if (modifier == "public") { advance(); visibility = "public"; modifier_seen = true; }
        }
        const Token method_start = peek();
        if (!match({lucy::TokenType::Function, lucy::TokenType::Def, lucy::TokenType::Func}))
            throw std::runtime_error("SyntaxError: class body may only contain methods or method modifiers");
        auto method = std::dynamic_pointer_cast<FunctionStmt>(function_statement());
        method->location = {method_start.line, method_start.column};
        method->is_static = is_static;
        method->visibility = visibility;
        m.push_back(method);
        skip_newlines();
    }
    consume(lucy::TokenType::RightBrace, "expected '}' to close class");
    return std::make_shared<ClassStmt>(n, base, std::move(m));
}

StmtPtr Parser::struct_statement()
{
    auto n = consume(lucy::TokenType::Identifier, "expected struct name").lexeme;
    skip_newlines();
    consume(lucy::TokenType::LeftBrace, "expected '{' after struct name");
    skip_newlines();
    std::vector<StructField> fields;
    std::vector<std::shared_ptr<FunctionStmt>> methods;
    while (!check(lucy::TokenType::RightBrace) && !check(lucy::TokenType::EndOfFile))
    {
        if (match({lucy::TokenType::Function, lucy::TokenType::Def, lucy::TokenType::Func}))
        {
            methods.push_back(std::dynamic_pointer_cast<FunctionStmt>(function_statement()));
            skip_newlines();
            continue;
        }
        auto field_name = consume(lucy::TokenType::Identifier, "expected struct field name").lexeme;
        std::string type_name;
        if (match({lucy::TokenType::Colon}))
        {
            if (!is_name_token(peek().type) && !check(lucy::TokenType::Identifier))
                throw std::runtime_error("SyntaxError: expected struct field type after ':'");
            type_name = advance().lexeme;
        }
        ExprPtr default_value = nullptr;
        if (match({lucy::TokenType::Equal}))
            default_value = expression();
        fields.emplace_back(field_name, type_name, default_value);
        if (!match({lucy::TokenType::Comma}))
            skip_newlines();
        else
            skip_newlines();
    }
    consume(lucy::TokenType::RightBrace, "expected '}' to close struct");
    return std::make_shared<StructStmt>(n, std::move(fields), std::move(methods));
}

StmtPtr Parser::try_statement()
{
    auto b = braced_block();
    skip_newlines();
    std::string type, name;
    StmtPtr cb = nullptr, fb = nullptr;
    if (match({lucy::TokenType::Catch}))
    {
        // catch Error as error { ... }
        if (check(lucy::TokenType::Identifier))
        {
            type = advance().lexeme;
            if (check(lucy::TokenType::As))
            {
                advance();
                name = consume(lucy::TokenType::Identifier, "expected exception variable name after 'as'").lexeme;
            }
        }
        skip_newlines();
        cb = braced_block();
        skip_newlines();
    }
    if (match({lucy::TokenType::Finally}))
    {
        skip_newlines();
        fb = braced_block();
    }
    return std::make_shared<TryStmt>(b, type, name, cb, fb);
}
StmtPtr Parser::import_statement()
{
    std::string m = consume(lucy::TokenType::Identifier, "expected module name after 'import'").lexeme;
    while (match({lucy::TokenType::Dot}))
        m += '.' + consume(lucy::TokenType::Identifier, "expected module component").lexeme;
    std::string a;
    if (match({lucy::TokenType::As}))
        a = consume(lucy::TokenType::Identifier, "expected alias after 'as'").lexeme;
    return std::make_shared<ImportStmt>(m, std::vector<std::string>{}, false, a);
}

ExprPtr Parser::expression()
{
    lucy::check_stack();

    if (expression_depth_ >= 64)
        throw std::runtime_error("SyntaxError: expression nesting exceeds the maximum depth of 64 at line " + std::to_string(peek().line) + ", column " + std::to_string(peek().column));
    struct DepthGuard { std::size_t &depth; explicit DepthGuard(std::size_t &d) : depth(d) { ++depth; } ~DepthGuard() { --depth; } } guard(expression_depth_);
    const Token start = peek();
    auto result = expression_impl();
    if (result && (result->location.line == 0 || result->location.column == 0))
        result->location = {start.line, start.column};
    return result;
}
ExprPtr Parser::expression_impl() { return ternary(); }
ExprPtr Parser::ternary()
{
    auto e = coalesce();
    if (match({lucy::TokenType::Question}))
    {
        auto a = expression();
        consume(lucy::TokenType::Colon, "expected ':' in ternary expression");
        return std::make_shared<Ternary>(e, a, expression());
    }
    return e;
}
ExprPtr Parser::coalesce()
{
    auto e = logical_or();
    if (match({lucy::TokenType::Coalesce}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, coalesce());
    }
    return e;
}
ExprPtr Parser::logical_or()
{
    auto e = logical_and();
    while (match({lucy::TokenType::Or}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, logical_and());
    }
    return e;
}
ExprPtr Parser::logical_and()
{
    auto e = bit_or();
    while (match({lucy::TokenType::And}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, bit_or());
    }
    return e;
}
ExprPtr Parser::bit_or()
{
    auto e = bit_xor();
    while (match({lucy::TokenType::BitOr}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, bit_xor());
    }
    return e;
}
ExprPtr Parser::bit_xor()
{
    auto e = bit_and();
    while (match({lucy::TokenType::BitXor}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, bit_and());
    }
    return e;
}
ExprPtr Parser::bit_and()
{
    auto e = equality();
    while (match({lucy::TokenType::BitAnd}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, equality());
    }
    return e;
}
ExprPtr Parser::equality()
{
    auto e = comparison();
    while (match({lucy::TokenType::EqualEqual, lucy::TokenType::BangEqual, lucy::TokenType::StrictEqual, lucy::TokenType::StrictNotEqual}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, comparison());
    }
    return e;
}
ExprPtr Parser::comparison()
{
    auto e = shift();
    while (match({lucy::TokenType::Greater, lucy::TokenType::GreaterEqual, lucy::TokenType::Less, lucy::TokenType::LessEqual, lucy::TokenType::Spaceship, lucy::TokenType::In}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, shift());
    }
    return e;
}
ExprPtr Parser::shift()
{
    auto e = range();
    while (match({lucy::TokenType::ShiftLeft, lucy::TokenType::ShiftRight}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, range());
    }
    return e;
}
ExprPtr Parser::range()
{
    auto e = term();
    if (match({lucy::TokenType::RangeInclusive, lucy::TokenType::RangeExclusive}))
    {
        auto o = previous();
        return std::make_shared<RangeExpr>(e, term(), o.type == lucy::TokenType::RangeInclusive);
    }
    return e;
}
ExprPtr Parser::term()
{
    auto e = factor();
    while (match({lucy::TokenType::Plus, lucy::TokenType::Minus}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, factor());
    }
    return e;
}
ExprPtr Parser::factor()
{
    auto e = power();
    while (match({lucy::TokenType::Star, lucy::TokenType::Slash, lucy::TokenType::Percent}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, power());
    }
    return e;
}
ExprPtr Parser::power()
{
    auto e = unary();
    if (match({lucy::TokenType::Power}))
    {
        auto o = previous();
        e = std::make_shared<Binary>(e, o, power());
    }
    return e;
}
ExprPtr Parser::unary()
{
    lucy::check_stack();

    if (unary_depth_ >= 64)
        throw std::runtime_error("SyntaxError: unary operator nesting exceeds the maximum depth of 64 at line " + std::to_string(peek().line) + ", column " + std::to_string(peek().column));
    struct DepthGuard { std::size_t &depth; explicit DepthGuard(std::size_t &d) : depth(d) { ++depth; } ~DepthGuard() { --depth; } } guard(unary_depth_);
    if (match({lucy::TokenType::Not, lucy::TokenType::Minus, lucy::TokenType::Plus, lucy::TokenType::BitNot, lucy::TokenType::Increment, lucy::TokenType::Decrement}))
    {
        auto o = previous();
        return std::make_shared<Unary>(o, unary());
    }
    return postfix();
}

ExprPtr Parser::postfix()
{
    auto e = primary();
    // "println -5" and "println [1, 2]" are calls with an argument, not a
    // subtraction or an index. Only the output commands get this treatment,
    // because for ordinary names "x -1" and "x [0]" mean arithmetic and indexing.
    const auto is_output_command = [](const ExprPtr& target) {
        const auto variable = std::dynamic_pointer_cast<Variable>(target);
        return variable && (variable->name == "print" || variable->name == "println" || variable->name == "eprint");
    };
    while (true)
    {
        // A line that starts with ".name" continues the expression above it:
        //   items
        //       .filter(...)
        //       .map(...)
        if (check(lucy::TokenType::Newline))
        {
            std::size_t ahead = current_;
            while (ahead < tokens_.size() && tokens_[ahead].type == lucy::TokenType::Newline) ++ahead;
            if (ahead < tokens_.size() && tokens_[ahead].type == lucy::TokenType::Dot) current_ = ahead;
        }
        if (is_output_command(e) && (check(lucy::TokenType::Minus) || check(lucy::TokenType::LeftBracket)))
        {
            std::vector<CallArg> a;
            a.emplace_back("", expression());
            while (match({lucy::TokenType::Comma}))
                a.emplace_back("", expression());
            e = std::make_shared<Call>(e, std::move(a));
        }
        else if (match({lucy::TokenType::LeftParen}))
        {
            std::vector<CallArg> a;
            bool named_seen = false;
            skip_group_newlines();
            if (!check(lucy::TokenType::RightParen))
                do
                {
                    skip_group_newlines();
                    if (check(lucy::TokenType::RightParen)) break;  // trailing comma
                    if (check(lucy::TokenType::Identifier) && current_ + 1 < tokens_.size() && tokens_[current_ + 1].type == lucy::TokenType::Colon)
                    {
                        std::string name = advance().lexeme;
                        advance();
                        a.emplace_back(name, expression());
                        named_seen = true;
                    }
                    else
                    {
                        if (named_seen)
                            throw std::runtime_error("SyntaxError: positional argument cannot follow named argument at line " + std::to_string(peek().line));
                        a.emplace_back("", expression());
                    }
                    skip_group_newlines();
                } while (match({lucy::TokenType::Comma}));

            skip_group_newlines();
            consume(lucy::TokenType::RightParen, "expected ')' after arguments");
            e = std::make_shared<Call>(e, std::move(a));
        }
        else if (match({lucy::TokenType::LeftBracket}))
        {
            skip_group_newlines();
            auto i = expression();
            skip_group_newlines();
            consume(lucy::TokenType::RightBracket, "expected ']' after index");
            e = std::make_shared<Index>(e, i);
        }
        else if (match({lucy::TokenType::Dot}))
        {
            if (!is_name_token(peek().type))
                throw std::runtime_error("SyntaxError: expected member name after '.'; found '" + peek().lexeme + "'");
            auto n = advance().lexeme;
            e = std::make_shared<Member>(e, n);
        }
        else if (match({lucy::TokenType::Increment, lucy::TokenType::Decrement}))
        {
            e = std::make_shared<Unary>(previous(), e, true);
        }
        else if ((std::dynamic_pointer_cast<Variable>(e) || std::dynamic_pointer_cast<Member>(e)) && command_style_possible())
        {
            auto callee = e;
            std::vector<CallArg> a;
            a.emplace_back("", expression());
            while (match({lucy::TokenType::Comma}))
                a.emplace_back("", expression());
            e = std::make_shared<Call>(callee, std::move(a));
        }
        else
            break;
    }
    return e;
}

ExprPtr Parser::lambda_expression()
{
    std::vector<Parameter> params;
    if (match({lucy::TokenType::LeftParen}))
    {
        skip_group_newlines();
        if (!check(lucy::TokenType::RightParen))
        {
            do
            {
                skip_group_newlines();
                std::string n = consume(lucy::TokenType::Identifier, "expected lambda parameter name").lexeme;
                ExprPtr d = nullptr;
                if (match({lucy::TokenType::Equal}))
                    d = expression();
                params.emplace_back(n, d);
                skip_group_newlines();
            } while (match({lucy::TokenType::Comma}));
        }
        skip_group_newlines();
        consume(lucy::TokenType::RightParen, "expected ')' after lambda parameters");
    }
    else
    {
        std::string n = consume(lucy::TokenType::Identifier, "expected lambda parameter name").lexeme;
        params.emplace_back(n);
    }
    consume(lucy::TokenType::Equal, "expected '=' after lambda parameters");
    consume(lucy::TokenType::Greater, "expected '>' after lambda '='");
    return std::make_shared<LambdaExpr>(std::move(params), expression());
}
ExprPtr Parser::primary()
{
    if (match({lucy::TokenType::Lambda}))
        return lambda_expression();
    if (match({lucy::TokenType::False}))
        return std::make_shared<Literal>(false);
    if (match({lucy::TokenType::True}))
        return std::make_shared<Literal>(true);
    if (match({lucy::TokenType::Nil}))
        return std::make_shared<Literal>(Value{});
    if (match({lucy::TokenType::Integer}))
    {
        std::string n = previous().lexeme;
        n.erase(std::remove(n.begin(), n.end(), '_'), n.end());
        int base = 10; size_t start = 0;
        if (n.size() > 2 && n[0] == '0' && (n[1] == 'x' || n[1] == 'X')) { base = 16; start = 2; }
        else if (n.size() > 2 && n[0] == '0' && (n[1] == 'b' || n[1] == 'B')) { base = 2; start = 2; }
        long long value = 0;
        for (size_t i = start; i < n.size(); ++i) {
            char c = n[i]; int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : c - 'A' + 10;
            if (d >= base) throw std::runtime_error("SyntaxError: invalid digit in integer literal '" + n + "'");
            if (value > (std::numeric_limits<long long>::max() - d) / base)
                throw std::runtime_error("SyntaxError: integer literal out of range '" + n + "'");
            value = value * base + d;
        }
        return std::make_shared<Literal>(value);
    }
    if (match({lucy::TokenType::Number})) {
        const std::string literal = previous().lexeme;
        try {
            const double value = std::stod(literal);
            if (!std::isfinite(value)) throw std::out_of_range("non-finite");
            return std::make_shared<Literal>(value);
        } catch (const std::exception &) {
            throw std::runtime_error("SyntaxError: number literal out of range '" + literal + "'");
        }
    }
    if (match({lucy::TokenType::String}))
        return std::make_shared<Literal>(previous().lexeme);
    if (match({lucy::TokenType::Backtick}))
        return std::make_shared<ShellExpr>(previous().lexeme);
    if (match({lucy::TokenType::Self}))
        return std::make_shared<Variable>("self");
    if (match({lucy::TokenType::Super})) {
        consume(lucy::TokenType::Dot, "expected '.' and a parent method after 'super'");
        auto method = consume(lucy::TokenType::Identifier, "expected parent method name after 'super.'");
        return std::make_shared<SuperExpr>(method.lexeme);
    }
    if (match({lucy::TokenType::New}))
        return std::make_shared<Variable>("new");
    if (match({lucy::TokenType::Identifier, lucy::TokenType::Default, lucy::TokenType::Case}))
        return std::make_shared<Variable>(previous().lexeme);
    if (match({lucy::TokenType::LeftBracket}))
    {
        std::vector<ExprPtr> a;
        skip_group_newlines();
        if (!check(lucy::TokenType::RightBracket))
        {
            do
            {
                skip_group_newlines();
                if (check(lucy::TokenType::RightBracket)) break;  // trailing comma
                a.push_back(expression());
                skip_group_newlines();
            } while (match({lucy::TokenType::Comma}));
        }
        skip_group_newlines();
        consume(lucy::TokenType::RightBracket, "expected ']' after array");
        return std::make_shared<ArrayExpr>(std::move(a));
    }
    if (match({lucy::TokenType::LeftBrace}))
    {
        std::vector<std::pair<std::string, ExprPtr>> a;
        skip_group_newlines();
        if (!check(lucy::TokenType::RightBrace))
        {
            do
            {
                skip_group_newlines();
                if (check(lucy::TokenType::RightBrace)) break;  // trailing comma
                std::string k;
                if (check(lucy::TokenType::String) || check(lucy::TokenType::Identifier) || is_name_token(peek().type))
                    k = advance().lexeme;
                else
                    throw std::runtime_error("SyntaxError: expected map key string or identifier");
                if (match({lucy::TokenType::Colon}))
                    a.push_back({k, expression()});
                else
                    throw std::runtime_error("SyntaxError: expected ':' after map key");
                skip_group_newlines();
            } while (match({lucy::TokenType::Comma}));
        }
        skip_group_newlines();
        consume(lucy::TokenType::RightBrace, "expected '}' after map");
        return std::make_shared<MapExpr>(std::move(a));
    }
    if (match({lucy::TokenType::LeftParen}))
    {
        skip_group_newlines();
        auto e = expression();
        skip_group_newlines();
        consume(lucy::TokenType::RightParen, "expected ')' after expression");
        return e;
    }
    throw std::runtime_error("SyntaxError: expected expression at line " + std::to_string(peek().line) + ", column " + std::to_string(peek().column));
}
