// NumOS device-side expression export — implementation.
// See export.h for the contract. No LVGL, no filesystem, no NVS.

#include "expr_export.h"

#include "MathAST.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <utility>
#include <vector>

namespace numos::expo {
namespace {

using vpam::ConstKind;
using vpam::DelimKind;
using vpam::FuncKind;
using vpam::MathNode;
using vpam::NodeType;
using vpam::NodePtr;
using vpam::OpKind;

struct Ir {
    enum class K {
        Num,
        Var,
        Const,
        Add,
        Sub,
        Mul,
        Div,
        Neg,
        Frac,
        Pow,
        Root,
        Paren,
        Abs,
        Call,
        LogBase,
    };
    K k = K::Num;
    std::string s;  // number text, variable name, constant or function name
    std::vector<Ir> kids;
};

bool fail(Error& err, const char* code, const std::string& path, std::string message) {
    err.code = code;
    err.path = path;
    err.message = std::move(message);
    return false;
}

std::string childPath(const std::string& path, std::size_t i) {
    return path.empty() ? std::to_string(i) : path + "." + std::to_string(i);
}

Ir makeIr(Ir::K k) {
    Ir e;
    e.k = k;
    return e;
}

Ir bin(Ir::K k, Ir a, Ir b) {
    Ir e = makeIr(k);
    e.kids.push_back(std::move(a));
    e.kids.push_back(std::move(b));
    return e;
}

Ir unary(Ir::K k, Ir a) {
    Ir e = makeIr(k);
    e.kids.push_back(std::move(a));
    return e;
}

bool normalizeNumber(const std::string& raw, std::string& out, Error& err,
                     const std::string& path) {
    std::string t;
    t.reserve(raw.size());
    for (char c : raw) {
        if (!std::isspace(static_cast<unsigned char>(c))) t.push_back(c);
    }
    if (t.empty() || t.size() > 64) {
        return fail(err, "E_NUM", path, "invalid number literal");
    }
    int dots = 0;
    int digits = 0;
    for (char c : t) {
        if (c >= '0' && c <= '9') {
            ++digits;
        } else if (c == '.') {
            if (++dots > 1) {
                return fail(err, "E_NUM", path, "more than one decimal point");
            }
        } else {
            return fail(err, "E_NUM", path,
                        "signs and exponents are nodes, not number text");
        }
    }
    if (digits == 0) return fail(err, "E_NUM", path, "number has no digits");
    if (t.front() == '.') t.insert(t.begin(), '0');
    if (t.back() == '.') t.push_back('0');
    out = std::move(t);
    return true;
}

bool resolveRow(const vpam::NodeRow& row, Ir& out, const std::string& path, Error& err);

bool resolveNode(const MathNode& node, Ir& out, const std::string& path, Error& err) {
    switch (node.type()) {
        case NodeType::Row:
            return resolveRow(static_cast<const vpam::NodeRow&>(node), out, path, err);

        case NodeType::Number: {
            const auto& n = static_cast<const vpam::NodeNumber&>(node);
            std::string v;
            if (!normalizeNumber(n.value(), v, err, path)) return false;
            out = makeIr(Ir::K::Num);
            out.s = std::move(v);
            return true;
        }

        case NodeType::Variable: {
            const auto& v = static_cast<const vpam::NodeVariable&>(node);
            const char* label = v.label();
            if (label == nullptr) return fail(err, "E_UNSUPPORTED_NODE", path, "null variable label");
            std::string name(label);
            if (name.empty() || name.size() > 64) {
                return fail(err, "E_UNSUPPORTED_NODE", path, "invalid variable name");
            }
            out = makeIr(Ir::K::Var);
            out.s = std::move(name);
            return true;
        }

        case NodeType::Constant: {
            const auto& c = static_cast<const vpam::NodeConstant&>(node);
            out = makeIr(Ir::K::Const);
            switch (c.constKind()) {
                case ConstKind::Pi: out.s = "pi"; return true;
                case ConstKind::E: out.s = "e"; return true;
                case ConstKind::Imag: out.s = "i"; return true;
            }
            return fail(err, "E_UNSUPPORTED_NODE", path, "unknown constant kind");
        }

        case NodeType::Fraction: {
            const auto& f = static_cast<const vpam::NodeFraction&>(node);
            Ir a, b;
            if (!resolveNode(*f.numerator(), a, childPath(path, 0), err)) return false;
            if (!resolveNode(*f.denominator(), b, childPath(path, 1), err)) return false;
            out = bin(Ir::K::Frac, std::move(a), std::move(b));
            return true;
        }

        case NodeType::Power: {
            const auto& p = static_cast<const vpam::NodePower&>(node);
            Ir a, b;
            if (!resolveNode(*p.base(), a, childPath(path, 0), err)) return false;
            if (!resolveNode(*p.exponent(), b, childPath(path, 1), err)) return false;
            out = bin(Ir::K::Pow, std::move(a), std::move(b));
            return true;
        }

        case NodeType::Root: {
            const auto& r = static_cast<const vpam::NodeRoot&>(node);
            Ir a, d;
            if (!resolveNode(*r.radicand(), a, childPath(path, 0), err)) return false;
            if (r.hasDegree()) {
                if (!resolveNode(*r.degree(), d, childPath(path, 1), err)) return false;
                out = bin(Ir::K::Root, std::move(a), std::move(d));
            } else {
                out = unary(Ir::K::Root, std::move(a));
            }
            return true;
        }

        case NodeType::Paren: {
            const auto& p = static_cast<const vpam::NodeParen&>(node);
            Ir a;
            if (!resolveNode(*p.content(), a, childPath(path, 0), err)) return false;
            switch (p.delimKind()) {
                case DelimKind::Paren: out = unary(Ir::K::Paren, std::move(a)); return true;
                case DelimKind::Bar: out = unary(Ir::K::Abs, std::move(a)); return true;
                default:
                    return fail(err, "E_UNSUPPORTED_DELIM", path,
                                "only parentheses and absolute bars are exportable");
            }
        }

        case NodeType::Function: {
            const auto& f = static_cast<const vpam::NodeFunction&>(node);
            const char* name = nullptr;
            switch (f.funcKind()) {
                case FuncKind::Sin: name = "sin"; break;
                case FuncKind::Cos: name = "cos"; break;
                case FuncKind::Tan: name = "tan"; break;
                case FuncKind::ArcSin: name = "asin"; break;
                case FuncKind::ArcCos: name = "acos"; break;
                case FuncKind::ArcTan: name = "atan"; break;
                case FuncKind::Ln: name = "ln"; break;
                case FuncKind::Log: name = "log10"; break;
                case FuncKind::Factorial:
                    return fail(err, "E_UNSUPPORTED_NODE", path,
                                "factorial is storable but not exportable in v1");
            }
            if (name == nullptr) return fail(err, "E_UNSUPPORTED_NODE", path, "unknown function");
            Ir a;
            if (!resolveNode(*f.argument(), a, childPath(path, 0), err)) return false;
            out = unary(Ir::K::Call, std::move(a));
            out.s = name;
            return true;
        }

        case NodeType::LogBase: {
            const auto& l = static_cast<const vpam::NodeLogBase&>(node);
            Ir arg, base;
            // numir order is (logb argument base).
            if (!resolveNode(*l.argument(), arg, childPath(path, 0), err)) return false;
            if (!resolveNode(*l.base(), base, childPath(path, 1), err)) return false;
            out = bin(Ir::K::LogBase, std::move(arg), std::move(base));
            return true;
        }

        case NodeType::Operator:
            return fail(err, "E_UNSUPPORTED_OPERATOR", path,
                        "operator outside a row");

        case NodeType::Empty:
            return fail(err, "E_INCOMPLETE", path, "empty slot");

        default:
            return fail(err, "E_UNSUPPORTED_NODE", path, "node is not in the v1 allowlist");
    }
}

bool resolveRow(const vpam::NodeRow& row, Ir& out, const std::string& path, Error& err) {
    const auto& kids = row.children();
    const std::size_t n = kids.size();
    if (n == 0) return fail(err, "E_EMPTY", path, "empty row");

    std::vector<Ir> terms;
    std::vector<OpKind> ops;
    std::size_t i = 0;

    auto isOp = [&](std::size_t k) { return kids[k]->type() == NodeType::Operator; };
    auto opOf = [&](std::size_t k) { return static_cast<const vpam::NodeOperator&>(*kids[k]).op(); };
    auto pushTerm = [&](std::size_t k) -> bool {
        Ir t;
        if (!resolveNode(*kids[k], t, childPath(path, k), err)) return false;
        terms.push_back(std::move(t));
        return true;
    };

    if (isOp(0)) {
        const OpKind op = opOf(0);
        if (op == OpKind::Sub || op == OpKind::Add) {
            i = 1;
            if (i >= n) return fail(err, "E_INCOMPLETE", childPath(path, 0), "leading operator with no operand");
            if (!pushTerm(i)) return false;
            if (op == OpKind::Sub) terms.back() = unary(Ir::K::Neg, std::move(terms.back()));
            i = 2;
        } else {
            return fail(err, "E_UNSUPPORTED_OPERATOR", childPath(path, 0),
                        "leading * or / is not a valid row");
        }
    } else {
        if (!pushTerm(0)) return false;
        i = 1;
    }

    while (i < n) {
        if (isOp(i)) {
            const OpKind op = opOf(i);
            if (op != OpKind::Add && op != OpKind::Sub && op != OpKind::Mul && op != OpKind::Div) {
                return fail(err, "E_UNSUPPORTED_OPERATOR", childPath(path, i),
                            "only + - * / are exportable");
            }
            ops.push_back(op);
            ++i;
            if (i >= n) return fail(err, "E_INCOMPLETE", path, "trailing operator");
            if (!pushTerm(i)) return false;
            ++i;
        } else {
            // Juxtaposition is implicit multiplication.
            ops.push_back(OpKind::Mul);
            if (!pushTerm(i)) return false;
            ++i;
        }
    }

    // foldPrecedence: multiplicative left-to-right, then additive left-to-right.
    std::vector<Ir> additive;
    std::vector<OpKind> addOps;
    Ir acc = std::move(terms[0]);
    for (std::size_t k = 0; k < ops.size(); ++k) {
        if (ops[k] == OpKind::Mul || ops[k] == OpKind::Div) {
            acc = bin(ops[k] == OpKind::Mul ? Ir::K::Mul : Ir::K::Div, std::move(acc),
                      std::move(terms[k + 1]));
        } else {
            additive.push_back(std::move(acc));
            addOps.push_back(ops[k]);
            acc = std::move(terms[k + 1]);
        }
    }
    additive.push_back(std::move(acc));

    Ir result = std::move(additive[0]);
    for (std::size_t k = 0; k < addOps.size(); ++k) {
        result = bin(addOps[k] == OpKind::Add ? Ir::K::Add : Ir::K::Sub, std::move(result),
                     std::move(additive[k + 1]));
    }
    out = std::move(result);
    return true;
}

std::string escapeString(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    for (char c : s) {
        if (c == '\\' || c == '"') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

void writeNumir(const Ir& e, std::string& out) {
    auto str = [&](const std::string& s) {
        out += '"';
        out += escapeString(s);
        out += '"';
    };
    switch (e.k) {
        case Ir::K::Num: out += "(num "; str(e.s); out += ')'; return;
        case Ir::K::Var: out += "(var "; str(e.s); out += ')'; return;
        case Ir::K::Const: out += "(const "; out += e.s; out += ')'; return;
        case Ir::K::Neg: out += "(neg "; writeNumir(e.kids[0], out); out += ')'; return;
        case Ir::K::Paren: out += "(paren "; writeNumir(e.kids[0], out); out += ')'; return;
        case Ir::K::Abs: out += "(abs "; writeNumir(e.kids[0], out); out += ')'; return;
        case Ir::K::Call:
            out += '(';
            out += e.s;
            out += ' ';
            writeNumir(e.kids[0], out);
            out += ')';
            return;
        case Ir::K::Add: out += "(add "; break;
        case Ir::K::Sub: out += "(sub "; break;
        case Ir::K::Mul: out += "(mul "; break;
        case Ir::K::Div: out += "(div "; break;
        case Ir::K::Frac: out += "(frac "; break;
        case Ir::K::Pow: out += "(pow "; break;
        case Ir::K::Root: out += "(root "; break;
        case Ir::K::LogBase: out += "(logb "; break;
    }
    writeNumir(e.kids[0], out);
    out += ' ';
    writeNumir(e.kids[1], out);
    out += ')';
}

int irDepth(const Ir& e) {
    int m = 0;
    for (const auto& k : e.kids) m = std::max(m, irDepth(k));
    return 1 + m;
}

// ── numast (authored tree) ──────────────────────────────────────────────────

bool writeNumastNode(const MathNode& node, std::string& out, int depth, const std::string& path,
                     Error& err) {
    if (depth > kMaxDepth) return fail(err, "E_DEPTH", path, "tree exceeds max depth");

    switch (node.type()) {
        case NodeType::Row: {
            const auto& row = static_cast<const vpam::NodeRow&>(node);
            out += "(row";
            for (std::size_t i = 0; i < row.children().size(); ++i) {
                out += ' ';
                if (!writeNumastNode(*row.children()[i], out, depth + 1, childPath(path, i), err)) {
                    return false;
                }
            }
            out += ')';
            return true;
        }
        case NodeType::Number: {
            const auto& n = static_cast<const vpam::NodeNumber&>(node);
            std::string v;
            if (!normalizeNumber(n.value(), v, err, path)) return false;
            out += "(num \"";
            out += escapeString(v);
            out += "\")";
            return true;
        }
        case NodeType::Variable: {
            const auto& v = static_cast<const vpam::NodeVariable&>(node);
            const char* label = v.label();
            if (label == nullptr) return fail(err, "E_UNSUPPORTED_NODE", path, "null label");
            out += "(var \"";
            out += escapeString(label);
            out += "\")";
            return true;
        }
        case NodeType::Constant: {
            const auto& c = static_cast<const vpam::NodeConstant&>(node);
            switch (c.constKind()) {
                case ConstKind::Pi: out += "(const pi)"; return true;
                case ConstKind::E: out += "(const e)"; return true;
                case ConstKind::Imag:
                    return fail(err, "E_UNSUPPORTED_NODE", path,
                                "numast 1 does not store the imaginary constant");
            }
            return false;
        }
        case NodeType::Operator: {
            const auto& o = static_cast<const vpam::NodeOperator&>(node);
            const char* name = nullptr;
            switch (o.op()) {
                case OpKind::Add: name = "add"; break;
                case OpKind::Sub: name = "sub"; break;
                case OpKind::Mul: name = "mul"; break;
                case OpKind::Div: name = "div"; break;
                case OpKind::PlusMinus: name = "plusminus"; break;
                default:
                    return fail(err, "E_UNSUPPORTED_OPERATOR", path,
                                "relation/unit operators are not storable");
            }
            out += "(op ";
            out += name;
            out += ')';
            return true;
        }
        case NodeType::Fraction: {
            const auto& f = static_cast<const vpam::NodeFraction&>(node);
            out += "(frac ";
            if (!writeNumastNode(*f.numerator(), out, depth + 1, childPath(path, 0), err)) return false;
            out += ' ';
            if (!writeNumastNode(*f.denominator(), out, depth + 1, childPath(path, 1), err)) return false;
            out += ')';
            return true;
        }
        case NodeType::Power: {
            const auto& p = static_cast<const vpam::NodePower&>(node);
            out += "(pow ";
            if (!writeNumastNode(*p.base(), out, depth + 1, childPath(path, 0), err)) return false;
            out += ' ';
            if (!writeNumastNode(*p.exponent(), out, depth + 1, childPath(path, 1), err)) return false;
            out += ')';
            return true;
        }
        case NodeType::Root: {
            const auto& r = static_cast<const vpam::NodeRoot&>(node);
            out += "(root ";
            if (!writeNumastNode(*r.radicand(), out, depth + 1, childPath(path, 0), err)) return false;
            if (r.hasDegree()) {
                out += ' ';
                if (!writeNumastNode(*r.degree(), out, depth + 1, childPath(path, 1), err)) return false;
            }
            out += ')';
            return true;
        }
        case NodeType::Paren: {
            const auto& p = static_cast<const vpam::NodeParen&>(node);
            const char* kind = nullptr;
            switch (p.delimKind()) {
                case DelimKind::Paren: kind = "paren"; break;
                case DelimKind::Bar: kind = "bar"; break;
                default:
                    return fail(err, "E_UNSUPPORTED_DELIM", path,
                                "only parentheses and bars are storable");
            }
            out += "(paren ";
            out += kind;
            out += ' ';
            if (!writeNumastNode(*p.content(), out, depth + 1, childPath(path, 0), err)) return false;
            out += ')';
            return true;
        }
        case NodeType::Function: {
            const auto& f = static_cast<const vpam::NodeFunction&>(node);
            const char* name = nullptr;
            switch (f.funcKind()) {
                case FuncKind::Sin: name = "sin"; break;
                case FuncKind::Cos: name = "cos"; break;
                case FuncKind::Tan: name = "tan"; break;
                case FuncKind::ArcSin: name = "asin"; break;
                case FuncKind::ArcCos: name = "acos"; break;
                case FuncKind::ArcTan: name = "atan"; break;
                case FuncKind::Ln: name = "ln"; break;
                case FuncKind::Log: name = "log10"; break;
                case FuncKind::Factorial: name = "fact"; break;
            }
            if (name == nullptr) return fail(err, "E_UNSUPPORTED_NODE", path, "unknown function");
            out += "(func ";
            out += name;
            out += ' ';
            if (!writeNumastNode(*f.argument(), out, depth + 1, childPath(path, 0), err)) return false;
            out += ')';
            return true;
        }
        case NodeType::LogBase: {
            const auto& l = static_cast<const vpam::NodeLogBase&>(node);
            out += "(logb ";
            if (!writeNumastNode(*l.base(), out, depth + 1, childPath(path, 0), err)) return false;
            out += ' ';
            if (!writeNumastNode(*l.argument(), out, depth + 1, childPath(path, 1), err)) return false;
            out += ')';
            return true;
        }
        case NodeType::Empty:
            out += "(empty)";
            return true;
        default:
            return fail(err, "E_UNSUPPORTED_NODE", path,
                        "node cannot be stored in numast 1");
    }
}

// ── numast parser ──────────────────────────────────────────────────────────

enum class Tok { LParen, RParen, Atom, Str };

struct Token {
    Tok k;
    std::string s;
};

bool tokenizeNumast(const std::string& in, std::vector<Token>& out, Error& err) {
    std::size_t i = 0;
    while (i < in.size()) {
        const char c = in[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        if (c == '(') {
            out.push_back({Tok::LParen, {}});
            ++i;
            continue;
        }
        if (c == ')') {
            out.push_back({Tok::RParen, {}});
            ++i;
            continue;
        }
        if (c == '"') {
            ++i;
            std::string s;
            bool closed = false;
            while (i < in.size()) {
                const char ch = in[i++];
                if (ch == '"') {
                    closed = true;
                    break;
                }
                if (ch == '\\' && i < in.size()) {
                    const char esc = in[i++];
                    switch (esc) {
                        case 'n': s.push_back('\n'); break;
                        case 't': s.push_back('\t'); break;
                        case 'r': s.push_back('\r'); break;
                        case '\\': s.push_back('\\'); break;
                        case '"': s.push_back('"'); break;
                        default:
                            return fail(err, "E_CORRUPT", "",
                                        "unsupported string escape in numast");
                    }
                } else {
                    s.push_back(ch);
                }
            }
            if (!closed) return fail(err, "E_CORRUPT", "", "unterminated string in numast");
            out.push_back({Tok::Str, std::move(s)});
            continue;
        }
        const std::size_t start = i;
        while (i < in.size()) {
            const char ch = in[i];
            if (std::isspace(static_cast<unsigned char>(ch)) || ch == '(' || ch == ')' ||
                ch == '"') {
                break;
            }
            ++i;
        }
        if (i == start) return fail(err, "E_CORRUPT", "", "empty atom in numast");
        out.push_back({Tok::Atom, in.substr(start, i - start)});
    }
    return true;
}

struct NumastParser {
    const std::vector<Token>& t;
    std::size_t i = 0;
    Error& err;

    bool accept(Tok k) {
        if (i < t.size() && t[i].k == k) {
            ++i;
            return true;
        }
        return false;
    }

    bool expect(Tok k, const char* what) {
        if (accept(k)) return true;
        return fail(err, "E_CORRUPT", "", std::string("expected ") + what);
    }

    bool atom(std::string& out) {
        if (i < t.size() && (t[i].k == Tok::Atom || t[i].k == Tok::Str)) {
            out = t[i++].s;
            return true;
        }
        return fail(err, "E_CORRUPT", "", "expected an atom");
    }

    NodePtr parseNode(int depth) {
        if (depth > kMaxDepth) {
            fail(err, "E_DEPTH", "", "numast tree exceeds max depth");
            return nullptr;
        }
        if (!expect(Tok::LParen, "`(`")) return nullptr;
        std::string head;
        if (!atom(head)) return nullptr;

        if (head == "row") {
            auto row = std::make_unique<vpam::NodeRow>();
            while (i < t.size() && t[i].k == Tok::LParen) {
                NodePtr child = parseNode(depth + 1);
                if (!child) return nullptr;
                row->appendChild(std::move(child));
            }
            if (!expect(Tok::RParen, "`)`")) return nullptr;
            return row;
        }

        if (head == "num") {
            std::string raw, v;
            if (!atom(raw)) return nullptr;
            if (!normalizeNumber(raw, v, err, "")) return nullptr;
            if (!expect(Tok::RParen, "`)`")) return nullptr;
            return std::make_unique<vpam::NodeNumber>(v);
        }

        if (head == "var") {
            std::string name;
            if (!atom(name)) return nullptr;
            NodePtr v;
            if (name == "Ans") {
                v = std::make_unique<vpam::NodeVariable>('#');
            } else if (name == "PreAns") {
                v = std::make_unique<vpam::NodeVariable>('$');
            } else if (name.size() == 1) {
                v = std::make_unique<vpam::NodeVariable>(name[0]);
            } else {
                fail(err, "E_CORRUPT", "", "multi-character variable in numast");
                return nullptr;
            }
            if (!expect(Tok::RParen, "`)`")) return nullptr;
            return v;
        }

        if (head == "const") {
            std::string c;
            if (!atom(c)) return nullptr;
            ConstKind kind;
            if (c == "pi") {
                kind = ConstKind::Pi;
            } else if (c == "e") {
                kind = ConstKind::E;
            } else {
                fail(err, "E_CORRUPT", "", "unknown constant in numast");
                return nullptr;
            }
            if (!expect(Tok::RParen, "`)`")) return nullptr;
            return std::make_unique<vpam::NodeConstant>(kind);
        }

        if (head == "op") {
            std::string name;
            if (!atom(name)) return nullptr;
            OpKind op;
            if (name == "add") {
                op = OpKind::Add;
            } else if (name == "sub") {
                op = OpKind::Sub;
            } else if (name == "mul") {
                op = OpKind::Mul;
            } else if (name == "div") {
                op = OpKind::Div;
            } else if (name == "plusminus") {
                op = OpKind::PlusMinus;
            } else {
                fail(err, "E_CORRUPT", "", "unknown operator in numast");
                return nullptr;
            }
            if (!expect(Tok::RParen, "`)`")) return nullptr;
            return std::make_unique<vpam::NodeOperator>(op);
        }

        if (head == "frac" || head == "pow" || head == "logb") {
            NodePtr a = parseNode(depth + 1);
            if (!a) return nullptr;
            NodePtr b = parseNode(depth + 1);
            if (!b) return nullptr;
            if (!expect(Tok::RParen, "`)`")) return nullptr;
            if (head == "frac") {
                return std::make_unique<vpam::NodeFraction>(std::move(a), std::move(b));
            }
            if (head == "pow") {
                return std::make_unique<vpam::NodePower>(std::move(a), std::move(b));
            }
            // numast stores (logb base argument), unlike numir's (argument base).
            return std::make_unique<vpam::NodeLogBase>(std::move(a), std::move(b));
        }

        if (head == "root") {
            NodePtr radicand = parseNode(depth + 1);
            if (!radicand) return nullptr;
            NodePtr degree;
            if (i < t.size() && t[i].k == Tok::LParen) {
                degree = parseNode(depth + 1);
                if (!degree) return nullptr;
            }
            if (!expect(Tok::RParen, "`)`")) return nullptr;
            return std::make_unique<vpam::NodeRoot>(std::move(radicand), std::move(degree));
        }

        if (head == "paren") {
            std::string kind;
            if (!atom(kind)) return nullptr;
            DelimKind d;
            if (kind == "paren") {
                d = DelimKind::Paren;
            } else if (kind == "bar") {
                d = DelimKind::Bar;
            } else {
                fail(err, "E_CORRUPT", "", "unknown delimiter in numast");
                return nullptr;
            }
            NodePtr content = parseNode(depth + 1);
            if (!content) return nullptr;
            if (!expect(Tok::RParen, "`)`")) return nullptr;
            return std::make_unique<vpam::NodeParen>(std::move(content), d);
        }

        if (head == "func") {
            std::string name;
            if (!atom(name)) return nullptr;
            FuncKind kind;
            if (name == "sin") {
                kind = FuncKind::Sin;
            } else if (name == "cos") {
                kind = FuncKind::Cos;
            } else if (name == "tan") {
                kind = FuncKind::Tan;
            } else if (name == "asin") {
                kind = FuncKind::ArcSin;
            } else if (name == "acos") {
                kind = FuncKind::ArcCos;
            } else if (name == "atan") {
                kind = FuncKind::ArcTan;
            } else if (name == "ln") {
                kind = FuncKind::Ln;
            } else if (name == "log10") {
                kind = FuncKind::Log;
            } else if (name == "fact") {
                kind = FuncKind::Factorial;
            } else {
                fail(err, "E_CORRUPT", "", "unknown function in numast");
                return nullptr;
            }
            NodePtr arg = parseNode(depth + 1);
            if (!arg) return nullptr;
            if (!expect(Tok::RParen, "`)`")) return nullptr;
            return std::make_unique<vpam::NodeFunction>(kind, std::move(arg));
        }

        if (head == "empty") {
            if (!expect(Tok::RParen, "`)`")) return nullptr;
            return std::make_unique<vpam::NodeEmpty>();
        }

        fail(err, "E_CORRUPT", "", "unknown node in numast");
        return nullptr;
    }
};

// Wrap trig calls so a radian-only target reproduces the device's DEG result.
// Forward trig: argument * pi / 180. Inverse trig: result * 180 / pi.
// Runs bottom-up; wrapped nodes are not revisited.
void applyDegreesPolicy(Ir& e) {
    for (auto& k : e.kids) applyDegreesPolicy(k);
    if (e.k != Ir::K::Call) return;
    const bool forward = e.s == "sin" || e.s == "cos" || e.s == "tan";
    const bool inverse = e.s == "asin" || e.s == "acos" || e.s == "atan";
    if (!forward && !inverse) return;

    Ir pi = makeIr(Ir::K::Const);
    pi.s = "pi";
    Ir k180 = makeIr(Ir::K::Num);
    k180.s = "180";

    if (forward) {
        // (sin ((arg)*(pi))/(180))
        e.kids[0] = bin(Ir::K::Div, bin(Ir::K::Mul, std::move(e.kids[0]), std::move(pi)),
                        std::move(k180));
    } else {
        // ((asin(arg))*(180))/(pi)
        Ir call = std::move(e);
        e = bin(Ir::K::Div, bin(Ir::K::Mul, std::move(call), std::move(k180)),
                std::move(pi));
    }
}

}  // namespace

Result exportNumir(const MathNode& root, Options options) {
    Result r;
    Ir tree;
    if (!resolveNode(root, tree, "", r.error)) return r;
    if (options.angleUnit == AngleUnit::Degrees && options.convertDegrees) {
        applyDegreesPolicy(tree);
    }
    if (irDepth(tree) > kMaxDepth) {
        fail(r.error, "E_DEPTH", "", "resolved tree exceeds max depth");
        return r;
    }
    std::string body;
    writeNumir(tree, body);
    std::string doc = "(numir 2 ";
    doc += body;
    doc += ')';
    if (doc.size() > kMaxNumirBytes) {
        fail(r.error, "E_SIZE", "", "numir document exceeds 2048 bytes");
        return r;
    }
    r.ok = true;
    r.text = std::move(doc);
    return r;
}

Result saveNumast(const MathNode& root) {
    Result r;
    std::string doc = "(numast 1 ";
    if (!writeNumastNode(root, doc, 1, "", r.error)) return r;
    doc += ')';
    if (doc.size() > kMaxNumastBytes) {
        fail(r.error, "E_SIZE", "", "numast document exceeds 8192 bytes");
        return r;
    }
    r.ok = true;
    r.text = std::move(doc);
    return r;
}

LoadResult loadNumast(const std::string& document) {
    LoadResult r;
    if (document.size() > kMaxNumastBytes) {
        fail(r.error, "E_SIZE", "", "numast document exceeds 8192 bytes");
        return r;
    }
    std::vector<Token> tokens;
    if (!tokenizeNumast(document, tokens, r.error)) return r;
    if (tokens.size() < 4) {
        fail(r.error, "E_CORRUPT", "", "numast document is too short");
        return r;
    }
    NumastParser p{tokens, 0, r.error};
    if (!p.expect(Tok::LParen, "`(`")) return r;
    std::string head;
    if (!p.atom(head) || head != "numast") {
        fail(r.error, "E_CORRUPT", "", "not a numast document");
        return r;
    }
    std::string version;
    if (!p.atom(version)) return r;
    if (version != "1") {
        fail(r.error, "E_VERSION", "", "unsupported numast version");
        return r;
    }
    NodePtr root = p.parseNode(1);
    if (!root) return r;
    if (!p.expect(Tok::RParen, "`)`")) return r;
    if (p.i != tokens.size()) {
        fail(r.error, "E_CORRUPT", "", "trailing tokens after numast document");
        return r;
    }
    r.ok = true;
    r.root = std::move(root);
    return r;
}

}  // namespace numos::expo
