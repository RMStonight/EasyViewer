#include "cad/XtReader.h"

#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace rcv::xt {
namespace {

using View = std::string_view;
constexpr int maxNodes = 2'000'000;
constexpr int maxArray = 2'000'000;
constexpr int maxScalars = 32'000'000;
constexpr double unset = std::numeric_limits<double>::quiet_NaN();

void require(bool ok, const char* message = "X_T 文本截断或记录无效。") {
    if (!ok) throw std::runtime_error(message);
}

void layout(bool ok) {
    require(ok, "不支持此 X_T 版本、节点或字段布局。请将模型另存为 STEP。");
}

void limit(bool ok) {
    require(ok, "X_T 超出本机预览的文件、节点或数组上限。");
}

// Parasolid XT Format Reference, "Embedded schemas", "Field types" and
// "Text". Only the listed 28101 and 30000 layouts relative to SCH_13006
// are accepted. 30000 appends an intersection_data pointer to node 38.
// Each code describes a transmitted scalar/tuple. Fixed arrays are repeated,
// the optional last field is repeated according to the record's array count.
struct Record {
    View fields;
    char array = 0;
};

enum class Schema { V28101, V30000 };

Schema schemaFor(View name, View headerName) {
    constexpr View base = "_13006";
    const auto separator = name.find('_', 4);
    layout(name.starts_with("SCH_") && separator != View::npos && separator > 4 && name.ends_with(base));
    layout(name.substr(4, separator - 4).find_first_not_of("0123456789") == View::npos);
    name.remove_suffix(base.size());
    layout(headerName.empty() || name == headerName);
    const auto version = name.substr(separator);
    if (version == "_28101") return Schema::V28101;
    layout(version == "_30000");
    return Schema::V30000;
}

Record record(int type, Schema schema) {
    switch (type) {
    case 10: return {"dppppppppp" "ffpppupup"};                    // Assembly
    case 11: return {"dpuppppppp"};                                // Instance
    case 12: return {"dpppppppp" "ffpppupuu" "ppppppppp" "dppppd"}; // Body
    case 13: return {"dpppppppp"};                                // Shell
    case 14: return {"dpfpppppcppppp"};                           // Face
    case 15: return {"dpppp"};                                    // Loop
    case 16: return {"dpfppppppp"};                               // Edge
    case 17: return {"pppppppppc"};                               // Fin
    case 18: return {"dpppppfp"};                                 // Vertex
    case 19: return {"dpppppcp"};                                 // Region
    case 29: return {"dppppv"};                                   // Point
    case 30: return {"dpppppcvv"};                                // Line
    case 31: return {"dpppppcvvvf"};                              // Circle
    case 32: return {"dpppppcvvvff"};                             // Ellipse
    case 38: return {schema == Schema::V28101 ? "dpppppcppppp" : "dpppppcpppppp"};
    case 40: return {"ffdffff", 'h'};                             // Intersection chart
    case 41: return {"cc", 'h'};                                  // Intersection limit
    case 45: return {"", 'f'};                                    // B-spline poles
    case 50: return {"dpppppcvvv"};                               // Plane
    case 51: return {"dpppppcvvfv"};                              // Cylinder
    case 52: return {"dpppppcvvfffv"};                            // Cone
    case 53: return {"dpppppcvfvv"};                              // Sphere
    case 54: return {"dpppppcvvffv"};                             // Torus
    case 56: return {"dpppppccpppffffpppp"};                      // Rolling ball blend
    case 59: return {"dpppppcnp"};                                // Blend boundary
    case 60: return {"dpppppcclpff"};                             // Offset
    case 67: return {"dpppppcpvf"};                               // Swept surface
    case 68: return {"dpppppcpvvvvffvf"};                         // Spun surface
    case 70: return {"dulpppdddpp"};                              // List
    case 74: return {"ddp", 'p'};                                 // Pointer block
    case 79: return {"", 'c'};                                    // Attribute identifier
    case 80: return {"ppduuuuuuuup" "llllllllllllll", 'u'};       // Attribute definition
    case 81: return {"dpppppp", 'p'};                             // Attribute
    case 82: return {"", 'd'};
    case 83: return {"", 'f'};
    case 84: return {"", 'c'};
    case 87: return {"", 'v'};
    case 98: return {"", 'w'};
    case 100: return {"dppp" "fffffffff" "vfdv"};                 // Transform
    case 124: return {"dpppppcpp"};                               // B-surface
    case 125: return {"iiiiu" "cccccccccccc" "pppp"};             // Surface data
    case 126: return {"llnndduuddlllunppppp"};                    // NURBS surface
    case 127: return {"", 'n'};                                   // Multiplicities
    case 128: return {"", 'f'};                                   // Knots
    case 133: return {"dpppppcpvvff"};                            // Trimmed curve
    case 134: return {"dpppppcpp"};                               // B-curve
    case 135: return {"up"};                                      // Curve data
    case 136: return {"ndndullluppp"};                            // NURBS curve
    case 137: return {"dpppppcpppf"};                             // Surface parameter curve
    case 141: return {"pppp"};                                    // Geometric owner
    case 204:                                                     // Intersection data
        layout(schema == Schema::V30000);
        return {"u", 'f'};
    default: throw std::runtime_error("X_T 包含尚不支持的节点类型。请将模型另存为 STEP。");
    }
}

int width(char code) {
    if (code == 'v' || code == 'h') return 3;
    return code == 'i' ? 2 : 1;
}

// Validate the typed links used to construct topology. Metadata pointers can
// refer to several classes and are checked for existence only.
bool targetAllowed(int type, int pos, int target) {
    const bool curve = (target >= 30 && target <= 38) || target == 133 || target == 134 || target == 137;
    switch (type) {
    case 10:
        if (pos == 18) return target == 11;
        break;
    case 11:
        if (pos == 3) return target == 10 || target == 12;
        if (pos == 4) return target == 100;
        if (pos == 5) return target == 10;
        if (pos >= 6) return target == 11;
        break;
    case 12:
        if (pos == 11) return target == 11;
        if (pos == 18) return target == 13;
        if (pos == 19) return (target >= 50 && target <= 68) || target == 124;
        if (pos == 20) return curve;
        if (pos == 21) return target == 29;
        if (pos == 24) return target == 19;
        if (pos == 25) return target == 16;
        if (pos == 26) return target == 18;
        break;
    case 13:
        if (pos == 2) return target == 12;
        if (pos == 3) return target == 13;
        if (pos == 4 || pos == 8) return target == 14;
        if (pos == 5) return target == 16;
        if (pos == 6) return target == 18;
        if (pos == 7) return target == 19;
        break;
    case 14:
        if (pos == 5) return target == 15;
        if (pos == 6 || pos == 13) return target == 13;
        if (pos == 7) return (target >= 50 && target <= 68) || target == 124;
        if (pos >= 3) return target == 14;
        break;
    case 15:
        if (pos == 2) return target == 17;
        if (pos == 3) return target == 14;
        if (pos == 4) return target == 15;
        break;
    case 16:
        if (pos == 3) return target == 17;
        if (pos == 6) return curve;
        if (pos == 9) return target == 12 || target == 13;
        if (pos >= 4 && pos <= 8) return target == 16;
        break;
    case 17:
        if (pos == 1) return target == 15;
        if (pos == 4) return target == 18;
        if (pos == 6) return target == 16;
        if (pos == 7) return curve;
        if (pos == 2 || pos == 3 || pos == 5 || pos == 8) return target == 17;
        break;
    case 18:
        if (pos == 2) return target == 17;
        if (pos == 3 || pos == 4) return target == 18;
        if (pos == 5) return target == 29;
        if (pos == 7) return target == 12 || target == 13;
        break;
    case 19:
        if (pos == 2) return target == 12;
        if (pos == 3 || pos == 4) return target == 19;
        if (pos == 5) return target == 13;
        break;
    case 38:
        if (pos == 9) return target == 40;
        if (pos == 10 || pos == 11) return target == 41;
        if (pos == 12) return target == 204;
        break;
    }
    return true;
}

class Reader {
public:
    explicit Reader(const std::function<bool()>& cancelled) : cancelled_(cancelled) {}

    Nodes read(std::span<char> bytes) {
        checkpoint();
        limit(bytes.size() <= MaxBytes);
        const auto headerSchema = header(bytes);
        layout(take() == 'T');
        constexpr View prefix = ": TRANSMIT FILE created by modeller version ";
        const View modeller = shortString();
        layout(modeller.starts_with(prefix) && modeller.size() > prefix.size()
               && modeller.find_first_not_of("0123456789", prefix.size()) == View::npos);
        const auto schema = schemaFor(shortString(), {headerSchema.constData(), size_t(headerSchema.size())});
        const int maxType = integer();
        layout(maxType > 1 && maxType < 32768 && integer() == 0);

        Nodes nodes;
        std::array<bool, 205> declared{};
        for (;;) {
            if (nodes.size() % 1024 == 0) checkpoint();
            const int type = integer();
            if (type == 1) {
                require(integer() == 0 && !nodes.isEmpty());
                skipSpace();
                require(input_.empty(), "X_T 结束标志之后有额外内容。");
                break;
            }
            limit(nodes.size() < maxNodes);
            layout(type > 1 && type <= maxType && type < int(declared.size()));
            const Record spec = record(type, schema);
            if (!declared[type]) {
                declaration(type, schema);
                declared[type] = true;
            }
            const int count = spec.array ? integer() : 0;
            limit(count >= 0 && count <= maxArray);
            const int id = integer();
            require(id > 0 && !nodes.contains(id), "X_T 节点编号无效或重复。");
            Node node{type, {}};
            int size = width(spec.array) * count;
            for (char code : spec.fields) size += width(code);
            limit(size <= remaining_);
            remaining_ -= size;
            // A string escape can represent nine spaces. The expanded
            // bound for a 500 MiB input exceeds even unsigned 32-bit range.
            require(quint64(count) <= quint64(input_.size()) * (spec.array == 'c' ? 9 : 1));
            node.values.reserve(size);
            for (char code : spec.fields) field(node.values, code);
            if (spec.array == 'c' && count) {
                require(take() == ' ');
                text(node.values, count);
            } else {
                for (int i = 0; i < count; ++i) {
                    if (i && i % 4096 == 0) checkpoint();
                    field(node.values, spec.array);
                }
            }
            nodes.insert(id, std::move(node));
        }
        validate(nodes, schema);
        return nodes;
    }

private:
    const std::function<bool()>& cancelled_;
    View input_;
    int remaining_ = maxScalars;

    void checkpoint() const {
        require(!cancelled_ || !cancelled_(), "已取消读取 X_T。");
    }

    // Physical line breaks can occur even in a number or a field name.
    // Compact the stream in place, preserving a leading delimiter on each line.
    QByteArray header(std::span<char> bytes) {
        const View file(bytes.data(), bytes.size());
        const auto head = file.substr(0, 65536);
        const auto marker = head.find("**END_OF_HEADER");
        const auto start = head.find_first_of("\r\n", marker);
        require(head.starts_with("**") && start != View::npos && head.substr(0, marker).find("**PARASOLID") != View::npos,
                "未找到有效的 Parasolid X_T 文件头。");
        QByteArray meta(bytes.data(), marker);
        meta.replace("\r", "").replace("\n", "");
        auto keyword = [&](QByteArray key) {
            const auto pos = meta.indexOf(";" + key + "=");
            if (pos < 0) return QByteArray{};
            const auto first = pos + key.size() + 2;
            const auto end = meta.indexOf(';', first);
            require(end > first);
            return meta.sliced(first, end - first);
        };
        const auto format = keyword("FORMAT"), guise = keyword("GUISE"), user = keyword("USFLD_SIZE");
        layout((format.isEmpty() || format == "text") && (guise.isEmpty() || guise == "transmit")
               && (user.isEmpty() || user == "0"));

        char* data = bytes.data();
        qsizetype out = 0;
        for (size_t i = start; i < bytes.size(); ++i) {
            if (i % (1024 * 1024) == 0) checkpoint();
            if (data[i] == '\r' || data[i] == '\n') {
                while (out && data[out - 1] == ' ') --out;
            } else {
                data[out++] = data[i];
            }
        }
        input_ = View(data, out);
        return keyword("SCH");
    }

    void skipSpace() {
        while (!input_.empty() && input_.front() == ' ') input_.remove_prefix(1);
    }

    char take() {
        require(!input_.empty());
        const char ch = input_.front();
        input_.remove_prefix(1);
        return ch;
    }

    char token() {
        skipSpace();
        return take();
    }

    template<typename T>
    T numeric() {
        skipSpace();
        const auto length = input_.substr(0, 96).find(' ');
        require(length != View::npos || input_.size() < 96);
        const auto part = input_.substr(0, length);
        const char* last = part.data() + part.size();
        T value{};
        const auto result = std::from_chars(part.data(), last, value);
        require(result.ec == std::errc{} && result.ptr == last && std::isfinite(value),
                "X_T 数字字段无效或超出范围。");
        input_.remove_prefix(part.size());
        return value;
    }

    int integer() { return numeric<int>(); }

    View shortString() {
        const int size = integer();
        require(size >= 0 && size <= 255 && take() == ' ' && input_.size() >= size_t(size));
        const View result = input_.substr(0, size);
        input_.remove_prefix(size);
        return result;
    }

    // The geometry layer accesses fields by offset. Even an insertion whose
    // primitive type matches its neighbour can change their meaning, so check
    // both the edit sequence and the new field definitions exactly.
    void declaration(int type, Schema schema) {
        const int count = integer();
        auto ops = [&](View codes) {
            for (char code : codes) layout(token() == code);
        };
        auto pointer = [&](char op, View name, int cls) {
            layout(token() == op && shortString() == name && integer() == cls && integer() == 0);
        };
        auto scalar = [&](char op, View name, char code) {
            layout(token() == op && shortString() == name && integer() == 0 && integer() == 0
                   && shortString() == View(&code, 1));
        };
        switch (type) {
        case 10:
        case 12:
            layout(count == (type == 10 ? 19 : 33));
            ops(type == 10 ? "CCCCCCC" : "CCCCCC");
            pointer('I', "mesh", 1006);
            pointer('I', "polyline", 1008);
            if (type == 10) {
                ops("CCCCCCCCCCZ");
                break;
            }
            ops("CCCCCCCD");
            pointer('I', "owner", 1040);
            ops("CCCCCC");
            pointer('I', "boundary_mesh", 1006);
            pointer('I', "boundary_polyline", 1008);
            ops("CCC");
            scalar('A', "index_map_offset", 'd');
            pointer('A', "index_map", 82);
            pointer('A', "node_id_index_map", 82);
            pointer('A', "schema_embedding_map", 82);
            pointer('A', "child", 12);
            scalar('A', "lowest_node_id", 'd');
            ops("Z");
            break;
        case 19:
            layout(count == 8);
            ops("CCCCCCC");
            pointer('A', "owner", 12);
            ops("Z");
            break;
        case 38:
            if (schema == Schema::V28101) {
                layout(count == 255);
                break;
            }
            layout(count == 12);
            ops("CCCCCCCCCCC");
            pointer('A', "intersection_data", 204);
            ops("Z");
            break;
        case 41:
            layout(count == 3);
            ops("C");
            scalar('I', "term_use", 'c');
            ops("CZ");
            break;
        case 70:
            layout(count == 11);
            ops("C");
            scalar('I', "list_type", 'u');
            scalar('I', "notransmit", 'l');
            ops("CCCDCCD");
            scalar('I', "finger_index", 'd');
            pointer('I', "finger_block", 1012);
            ops("CZ");
            break;
        case 74:
            layout(count == 4);
            ops("C");
            scalar('I', "index_map_offset", 'd');
            ops("CCZ");
            break;
        case 204:
            layout(count == 2 && shortString() == "INTERSECTION_DATA");
            shortString(); // description
            layout(shortString() == "uv_type" && integer() == 0 && integer() == 0 && shortString() == "u");
            layout(shortString() == "values" && integer() == 0 && integer() == 1 && shortString() == "f");
            ops("T");
            break;
        default:
            layout(count == 255);
        }
    }

    void text(QVector<double>& values, int count) {
        for (int i = 0; i < count; ++i) {
            if (i % 4096 == 0) checkpoint();
            char ch = take();
            if (ch == '\\') {
                switch (take()) {
                case '0': ch = 0; break;
                case 'n': ch = '\r'; break;
                case 'r': ch = '\n'; break;
                case '\\': break;
                case '9':
                    require(count - i >= 9);
                    for (int j = 0; j < 8; ++j) values.append(' ');
                    i += 8;
                    ch = ' ';
                    break;
                default: throw std::runtime_error("X_T 字符串转义无效。");
                }
            }
            values.append(static_cast<unsigned char>(ch));
        }
    }

    void field(QVector<double>& values, char code) {
        skipSpace();
        require(!input_.empty());
        if (input_.front() == '?') {
            require(code != 'p');
            input_.remove_prefix(1);
            for (int i = 0; i < width(code); ++i) values.append(unset);
        } else if (code == 'c') {
            values.append(static_cast<unsigned char>(take()));
        } else if (code == 'l') {
            const char ch = take();
            require(ch == 'T' || ch == 'F');
            values.append(ch == 'T');
        } else if (code == 'f' || code == 'i' || code == 'v' || code == 'h') {
            for (int i = 0; i < width(code); ++i) values.append(numeric<double>());
        } else {
            const int n = integer();
            if (code == 'p') require(n >= 0);
            if (code == 'u') require(n >= 0 && n <= 255);
            if (code == 'n') require(n >= -32768 && n <= 32767);
            if (code == 'w') require(n >= -32768 && n <= 65535);
            values.append(n);
        }
    }

    void validate(Nodes& nodes, Schema schema) const {
        int remaining = 0;
        for (Node& node : nodes) {
            if (--remaining <= 0) {
                checkpoint();
                remaining = 1024;
            }
            const auto spec = record(node.type, schema);
            auto reference = [&](int i) {
                const int id = node.ref(i);
                if (!id) return;
                const auto target = nodes.constFind(id);
                if (target != nodes.cend()) {
                    require(targetAllowed(node.type, i, target->type), "X_T 拓扑引用类型错误。");
                    return;
                }
                // A transmit need not include the whole source partition.
                // Optional neighbour links outside it are null (XT §Unresolved
                // indices). Do not silently drop a geometric dependency.
                const bool neighbour = (node.type == 12 && (i == 12 || i == 13))
                                    || (node.type == 10 && (i == 13 || i == 14))
                                    || (node.type == 80 && i == 0);
                require(neighbour, "X_T 几何或拓扑引用缺失。");
                node.values[i] = 0;
            };
            int pos = 0;
            for (char code : spec.fields) {
                if (code == 'p') reference(pos);
                pos += width(code);
            }
            if (spec.array == 'p')
                for (; pos < node.values.size(); ++pos) {
                    if (pos % 4096 == 0) checkpoint();
                    reference(pos);
                }
        }
    }
};
} // namespace

double Node::number(int i) const {
    require(i >= 0 && i < values.size() && std::isfinite(values[i]), "X_T 所需字段不存在或无效。");
    return values[i];
}

int Node::ref(int i) const {
    const double n = number(i);
    require(n >= 0 && n <= std::numeric_limits<int>::max() && std::trunc(n) == n,
            "X_T 引用编号无效。");
    return int(n);
}

Nodes decodeInPlace(std::span<char> data, const std::function<bool()>& cancelled) {
    return Reader(cancelled).read(data);
}

Nodes decode(QByteArray data, const std::function<bool()>& cancelled) {
    limit(data.size() <= MaxBytes); // Check before detaching a shared array.
    return decodeInPlace({data.data(), size_t(data.size())}, cancelled);
}
} // namespace rcv::xt
