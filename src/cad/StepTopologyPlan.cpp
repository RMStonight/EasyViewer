#include "cad/StepTopologyPlan.h"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rcv {
namespace {
using Text = std::string_view;
enum Kind { Other, Curve, Edge, Loop, Bound, Outer, Face, Open, Closed, Solid,
            Style, Surface, Brep, Layer, Colors, Vertex };
struct Row {
    int id, start, args, end;
    Kind kind;
    bool drop = false, replaced = false;
    unsigned char incoming = 0; // saturated at three, for exclusive edge pairing
};
struct Ref { int start, end, id; };
void require(bool ok) { if (!ok) throw UnsafeTopology{}; }
bool namedList(Text fields, size_t count) {
    if (!count || !fields.starts_with("(s,(#") || !fields.ends_with("));")) return false;
    fields.remove_prefix(5);
    for (size_t i=1; i<count; ++i) {
        if (!fields.starts_with(",#")) return false;
        fields.remove_prefix(2);
    }
    return fields=="));";
}

Kind kind(Text t) {
    if (t=="EDGE_CURVE") return Curve;
    if (t=="ORIENTED_EDGE") return Edge;
    if (t=="EDGE_LOOP") return Loop;
    if (t=="FACE_BOUND") return Bound;
    if (t=="FACE_OUTER_BOUND") return Outer;
    if (t=="ADVANCED_FACE") return Face;
    if (t=="OPEN_SHELL") return Open;
    if (t=="CLOSED_SHELL") return Closed;
    if (t=="MANIFOLD_SOLID_BREP") return Solid;
    if (t=="STYLED_ITEM") return Style;
    if (t=="SHELL_BASED_SURFACE_MODEL") return Surface;
    if (t=="ADVANCED_BREP_SHAPE_REPRESENTATION" || t=="SHAPE_REPRESENTATION") return Brep;
    if (t=="PRESENTATION_LAYER_ASSIGNMENT") return Layer;
    if (t=="MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION") return Colors;
    if (t=="VERTEX_POINT") return Vertex;
    return Other;
}

// This is a deliberately narrow recovery grammar. OCCT still parses and checks
// both streams. Ignore quoted contents and comments, including fake labels.
class Index {
    std::string& b;
    const int n;
    const std::function<void()>& check;
    int number(int& i) const {
        int x{};
        auto r = std::from_chars(b.data()+i,b.data()+n,x);
        require(r.ec==std::errc{} && x>0);
        i=int(r.ptr-b.data());
        return x;
    }
    int white(int i) const {
        while (i<n && std::isspace(static_cast<unsigned char>(b[i]))) ++i;
        return i;
    }
    bool quoted(int& i) const {
        if (b[i]!='\'' && b[i]!='"') return false;
        char q=b[i];
        for (;;) {
            ++i;
            while (i<n && b[i]!=q) ++i;
            require(i<n);
            if (i+1==n || b[i+1]!=q) break;
            ++i; // doubled quote inside a string
        }
        return true;
    }
public:
    std::vector<Row> rows;
    int insertAt = -1;
    Index(std::string& bytes, const std::function<void()>& stop)
        : b(bytes), n(int(bytes.size())), check(stop) {
        rows.reserve(n/80);
        int phase=0;
        for (int i=0;i<n;) {
            i=white(i);
            if (i==n) break;
            const int start=i;
            int depth=0;
            for (;i<n;++i) {
                if (quoted(i)) continue;
                if (b[i]=='/' && i+1<n && b[i+1]=='*') {
                    auto j=b.find("*/",i+2);
                    require(j!=std::string::npos);
                    std::fill(b.begin()+i,b.begin()+j+2,' ');
                    i=int(j)+1;
                    continue;
                }
                if (b[i]=='(') require(++depth<=256);
                if (b[i]==')') require(--depth>=0);
                if (b[i]==';') break;
            }
            require(!depth && i<n);
            int p=white(start);
            ++i;
            const auto line=Text(b).substr(p,i-p);
            if (phase==0 && line=="ISO-10303-21;") ++phase;
            else if (phase==1 && line=="HEADER;") ++phase;
            else if (phase==2 && line=="ENDSEC;") ++phase;
            else if (phase==2) require(b[p]!='#' && !line.starts_with("DATA"));
            else if (phase==3 && line=="DATA;") ++phase;
            else if (phase==4 && line=="ENDSEC;") { insertAt=p; ++phase; }
            else if (phase==5 && line=="END-ISO-10303-21;") ++phase;
            else {
                require(phase==4 && b[p++]=='#');
                int id=number(p);
                p=white(p);
                require(p<i && b[p++]=='=');
                p=white(p);
                int name=p;
                while (p<i && (std::isalnum(static_cast<unsigned char>(b[p])) || b[p]=='_')) ++p;
                auto type=kind(Text(b).substr(name,p-name));
                p=white(p);
                require(p<i && b[p]=='(' && rows.size()<4000000);
                rows.push_back({id,start,p,i,type});
                if (rows.size()%16384==0) check();
            }
        }
        require(phase==6 && !rows.empty());
        std::sort(rows.begin(),rows.end(),[](auto& a,auto& c){return a.id<c.id;});
        for (size_t j=1;j<rows.size();++j) require(rows[j-1].id!=rows[j].id);
    }
    Row& at(int id) {
        require(id>0);
        if (size_t(id)<=rows.size() && rows[id-1].id==id) return rows[id-1];
        auto it=std::lower_bound(rows.begin(),rows.end(),id,[](auto& r,int v){return r.id<v;});
        require(it!=rows.end() && it->id==id);
        return *it;
    }
    // Normalize only for matching known fields. Actual edits use byte spans.
    std::vector<Ref> refs(const Row& r, std::string* signature=nullptr) const {
        std::vector<Ref> out;
        for (int i=r.args;i<r.end;++i) {
            if (quoted(i)) { if (signature) *signature+='s'; continue; }
            if (b[i]=='#') {
                int start=i++;
                int id=number(i);
                require(out.size()<500000);
                out.push_back({start,i,id});
                --i;
                if (signature) *signature+='#';
            } else if (signature && !std::isspace(static_cast<unsigned char>(b[i]))) *signature+=b[i];
        }
        return out;
    }
    // Check all trimming loops, including inner holes. Require identity of
    // adjacent source vertices. Ambiguous or nested edge uses stay excluded.
    bool closedFace(const Row& face, std::vector<int>* sides=nullptr) {
        auto list=refs(face);
        if (list.size()<2) return false;
        list.pop_back(); // supporting surface
        int outer=0;
        for (auto v:list) {
            auto& bound=at(v.id);
            if (bound.kind==Outer) ++outer;
            else if (bound.kind!=Bound) return false;
            std::string orientation;
            auto wire=refs(bound,sides ? &orientation : nullptr);
            if (wire.size()!=1 || at(wire[0].id).kind!=Loop) return false;
            if (sides && (bound.incoming!=1 || at(wire[0].id).incoming!=1 ||
                          (orientation!="(s,#,.T.);" && orientation!="(s,#,.F.);"))) return false;
            int first=0, end=0;
            for (auto use:refs(at(wire[0].id))) {
                auto& edge=at(use.id);
                std::string fields;
                auto link=refs(edge,&fields);
                if (edge.kind!=Edge || link.size()!=1 || at(link[0].id).kind!=Curve) return false;
                auto pair=refs(at(link[0].id));
                if (pair.size()!=3 || at(pair[0].id).kind!=Vertex || at(pair[1].id).kind!=Vertex) return false;
                if (fields=="(s,*,*,#,.F.);") std::swap(pair[0],pair[1]);
                else if (fields!="(s,*,*,#,.T.);") return false;
                if (sides) {
                    const int curve=link[0].id;
                    if (edge.incoming!=1 || at(curve).incoming!=2 || sides->size()>=500000) return false;
                    const bool forward=(fields=="(s,*,*,#,.T.);") == (orientation=="(s,#,.T.);");
                    sides->push_back(forward ? curve : -curve);
                }
                if (end && end!=pair[0].id) return false;
                if (!first) first=pair[0].id;
                end=pair[1].id;
            }
            if (!first || end!=first) return false;
        }
        return outer==1 || list.size()==1;
    }

    // A shell list may have lost references to faces which are still present
    // in the file. Follow only paired, opposite uses of the same source curve.
    // Accept a connected component only if it accounts for the whole list,
    // has no other owner and every boundary edge has exactly two uses.
    using FaceGroups = std::map<int,std::vector<int>>;
    FaceGroups detached(const StepIssues& issues) {
        FaceGroups sides, found;
        std::unordered_map<int,int> owner;
        for (const auto& [id,issue]:issues) if (issue.kind==StepIssue::ShellMember) {
            for (auto ref:refs(at(id))) if (at(ref.id).kind==Face) {
                if (sides.size()>=100000) return {};
                sides.try_emplace(ref.id);
            }
        }
        int count=0;
        for (const auto& face:rows) {
            if (++count%16384==0) check();
            if (face.kind!=Face || face.drop || (face.incoming && !sides.contains(face.id))) continue;
            std::vector<int> edges;
            if (face.incoming>1 || !closedFace(face,&edges)) continue;
            if (owner.size()+edges.size()>500000 || sides.size()>=100000) return {};
            for (int e:edges) {
                auto [it,unique]=owner.emplace(e,face.id);
                if (!unique) it->second=0;
            }
            sides[face.id]=std::move(edges);
        }
        for (const auto& [id,issue]:issues) if (issue.kind==StepIssue::ShellMember) {
            check();
            const auto links=refs(at(id));
            std::set<int> direct;
            for (auto ref:links) if (at(ref.id).kind==Face) direct.insert(ref.id);
            if (direct.empty() || direct.size()+issue.badFaceSlots.size()!=links.size()) continue;
            std::vector<int> pending{*direct.begin()}, extra;
            std::set<int> seen;
            bool valid=true;
            while (valid && !pending.empty()) {
                int face=pending.back();
                pending.pop_back();
                if (!seen.insert(face).second) continue;
                if (seen.size()%128==0) check();
                if (seen.size()>links.size() || sides.at(face).empty()) { valid=false; break; }
                bool anchored=direct.contains(face);
                for (int e:sides.at(face)) {
                    auto other=owner.find(-e);
                    if (other==owner.end() || !other->second) { valid=false; break; }
                    if (direct.contains(other->second)) anchored=true;
                    else if (at(other->second).incoming) { valid=false; break; }
                    pending.push_back(other->second);
                }
                if (!anchored) valid=false;
                if (!direct.contains(face)) extra.push_back(face);
            }
            if (valid && seen.size()==links.size() && extra.size()==issue.badFaceSlots.size())
                found.emplace(id,std::move(extra));
        }
        return found;
    }
    void prune(const Row& r, const std::vector<Ref>& list) {
        int a=-1,c=-1;
        for (auto x:list) if (at(x.id).drop) {
            int l=x.start,h=x.end;
            while (l>=r.args && b[l]!='(') --l;
            while (h<r.end && b[h]!=')') ++h;
            require(l>r.args && h<r.end && (a<0 || (a==l && c==h)));
            a=l; c=h;
        }
        require(a>=0);
        std::string kept;
        for (int i=a+1;i<c;++i)
            require(std::isdigit((unsigned char)b[i]) || std::isspace((unsigned char)b[i]) || b[i]==',' || b[i]=='#');
        for (auto x:list) if (x.start>a && x.end<=c && !at(x.id).drop) {
            if (!kept.empty()) kept+=',';
            kept+=b.substr(x.start,x.end-x.start);
        }
        require(!kept.empty() && kept.size()<size_t(c-a));
        std::fill(b.begin()+a+1,b.begin()+c,' ');
        std::copy(kept.begin(),kept.end(),b.begin()+a+1);
    }
};
}

StepTopologyPlan isolateTopology(std::string source, const StepIssues& issues,
                                 const std::function<void()>& check, bool allowSheets) {
    require(!issues.empty() && source.size()<=(320u<<20));
    StepTopologyPlan plan;
    Index index(source,check);
    int errors=0;
    for (const auto& [id,issue]:issues) {
        auto& r=index.at(id);
        std::string fields;
        auto links=index.refs(r,&fields);
        if (issue.kind==StepIssue::MissingCurve)
            require(r.kind==Curve && (fields=="(s,#,#,$,.T.);" || fields=="(s,#,#,$,.F.);"));
        else if (issue.kind==StepIssue::EdgeElement)
            require(r.kind==Edge && (fields=="(s,*,*,#,.T.);" || fields=="(s,*,*,#,.F.);")
                    && index.at(links[0].id).kind==Closed);
        else if (issue.kind==StepIssue::LoopMember) {
            require(r.kind==Loop && namedList(fields,links.size()));
            int wrong=0;
            for (auto x:links) {
                auto k=index.at(x.id).kind;
                if (k==Closed) ++wrong;
                else require(k==Edge);
            }
            require(wrong==1);
        } else {
            require(r.kind==Closed && namedList(fields,links.size()) && !issue.badFaceSlots.empty());
            std::vector<int> wrong;
            for (size_t i=0; i<links.size(); ++i) {
                const auto type=index.at(links[i].id).kind;
                if (type==Loop) wrong.push_back(int(i)+1);
                else require(type==Face);
            }
            require(wrong==issue.badFaceSlots);
            ++plan.closedShells;
        }
        errors+=issue.kind==StepIssue::ShellMember ? int(issue.badFaceSlots.size()) : 1;
        require(errors<=4096);
        r.drop=true;
    }

    if (plan.closedShells) {
        // Check the whole graph before using adjacency to recover a shell.
        // OCCT accepts an oriented edge in an edge_element slot because it
        // derives from EDGE. Such an alias can point into an unrelated part.
        int count=0;
        for (auto& r:index.rows) {
            if (++count%16384==0) check();
            for (auto ref:index.refs(r)) {
                auto& target=index.at(ref.id);
                if (target.incoming<3) ++target.incoming;
                if (r.kind!=Edge || target.kind!=Edge) continue;
                std::string fields;
                index.refs(r,&fields);
                const auto basis=index.refs(target);
                require(++errors<=4096 && (fields=="(s,*,*,#,.T.);" || fields=="(s,*,*,#,.F.);")
                        && basis.size()==1 && index.at(basis.front().id).kind==Curve);
                r.drop=true;
                ++plan.nestedEdges;
            }
        }
    }

    // Propagate only through required topology links. Never follow a corrupt
    // edge forward into the unrelated shell that it happens to name.
    auto dropped=[&](Ref x){return index.at(x.id).drop;};
    auto requiredLink=[](Kind owner,Kind child) {
        switch (owner) {
        case Edge: return child==Curve || child==Edge;
        case Loop: return child==Edge;
        case Bound: case Outer: return child==Loop;
        case Face: return child==Bound || child==Outer;
        case Open: case Closed: return child==Face;
        case Solid: return child==Closed;
        default: return false;
        }
    };
    for (int round=0;;++round) {
        require(round<32);
        bool changed=false;
        int count=0;
        for (auto& r:index.rows) {
            if (++count%32768==0) check();
            if (r.drop || r.kind<Edge || r.kind>Solid) continue;
            auto links=index.refs(r);
            for (auto ref:links) if (dropped(ref)) {
                require(requiredLink(r.kind,index.at(ref.id).kind));
                r.drop=changed=true;
            }
        }
        if (!changed) break;
    }

    // Each broken closed shell must have one supported owner. Generate
    // individual open sheets, never a closed body with some faces removed.
    long long next=1LL+index.rows.back().id;
    std::string extra;
    std::map<int,std::string> fragments;
    const auto detached=plan.closedShells && allowSheets ? index.detached(issues) : Index::FaceGroups{};
    for (auto& r:index.rows) if (r.drop) {
        if (r.kind==Face) ++plan.badFaces;
        if (r.kind==Open) {
            require(index.refs(r).size()==1);
            ++plan.openShells;
        }
        if (r.kind!=Closed) continue;
        auto& items=fragments[r.id];
        auto addSheet=[&](const Row& face) {
            require(face.kind==Face);
            if (face.drop) return;
            require(++plan.candidates<=100000);
            if (plan.candidates%128==0) check();
            if (!allowSheets || !index.closedFace(face)) return;
            require(next<INT_MAX && plan.sheets.insert(face.id).second);
            if (!items.empty()) items+=',';
            auto label="#"+std::to_string(next++);
            items+=label;
            extra+=label+"=OPEN_SHELL('',(#"+std::to_string(face.id)+"));\n";
        };
        for (auto ref:index.refs(r)) {
            const auto& face=index.at(ref.id);
            // The loop can be a valid boundary of an entirely different
            // part. Neither traverse nor delete it through this bad link.
            if (face.kind==Loop && issues.contains(r.id)) continue;
            addSheet(face);
        }
        if (auto it=detached.find(r.id); it!=detached.end()) {
            for (int id:it->second) addSheet(index.at(id));
            plan.detachedFaces+=int(it->second.size());
        }
    }
    auto takeSheets=[&](int id) {
        auto entry=fragments.extract(id);
        require(!entry.empty());
        return std::move(entry.mapped());
    };
    for (auto& r:index.rows) if (r.drop && r.kind==Solid) {
        ++plan.solids;
        auto shell=index.refs(r);
        require(shell.size()==1 && index.at(shell[0].id).kind==Closed && dropped(shell[0]));
        auto items=takeSheets(shell[0].id);
        if (!items.empty()) {
            extra+="#"+std::to_string(r.id)+"=SHELL_BASED_SURFACE_MODEL('',("+items+"));\n";
            r.drop=false;
            r.replaced=true;
            plan.affectedItems.insert(r.id);
        }
    }
    require(plan.closedShells || (plan.badFaces && (plan.solids || plan.openShells)));
    for (auto type:{Style,Layer,Colors}) for (auto& r:index.rows) if (r.kind==type) {
        auto links=index.refs(r);
        auto live=std::count_if(links.begin(),links.end(),[&](auto ref){return !dropped(ref);});
        if (type==Style) r.drop=size_t(live)!=links.size();
        else r.drop=live==(type==Colors ? 1 : 0);
    }
    int count=0;
    for (auto& r:index.rows) {
        if (++count%16384==0) check();
        auto list=index.refs(r);
        bool removed=false, replaced=false;
        for (auto x:list) {
            auto& target=index.at(x.id); // also checks dangling references
            removed|=target.drop;
            replaced|=target.replaced;
        }
        if (r.drop || r.replaced) {
            std::fill(source.begin()+r.start,source.begin()+r.end,' ');
            continue;
        }
        if (replaced) {
            require(r.kind==Brep || r.kind==Style || r.kind==Layer);
            if (r.kind==Brep) {
                auto text="#"+std::to_string(r.id)+"=SHAPE_REPRESENTATION";
                require(text.size()<=size_t(r.args-r.start));
                std::fill(source.begin()+r.start,source.begin()+r.args,' ');
                std::copy(text.begin(),text.end(),source.begin()+r.start);
            }
        }
        if (!removed) continue;
        require(r.kind==Surface || r.kind==Brep || r.kind==Layer || r.kind==Colors);
        if (r.kind==Surface && std::any_of(list.begin(),list.end(),[&](Ref x){
                return dropped(x) && index.at(x.id).kind==Closed;
            })) {
            // An existing surface model can contain both open and closed
            // shells. Preserve its identity, name, ordering and intact shells.
            std::string fields, items;
            index.refs(r,&fields);
            require(namedList(fields,list.size()));
            for (auto x:list) {
                const auto& shell=index.at(x.id);
                require(shell.kind==Open || shell.kind==Closed);
                if (shell.drop && shell.kind==Open) continue;
                auto value=shell.drop ? takeSheets(x.id) : source.substr(x.start,x.end-x.start);
                if (value.empty()) continue;
                if (!items.empty()) items+=',';
                items+=value;
            }
            require(!items.empty());
            extra+=source.substr(r.start,list.front().start-r.start)+items+
                   source.substr(list.back().end,r.end-list.back().end);
            extra+='\n';
            std::fill(source.begin()+r.start,source.begin()+r.end,' ');
            plan.affectedItems.insert(r.id);
            continue;
        }
        if (r.kind==Surface || r.kind==Brep) {
            for (auto x:list) if (dropped(x))
                require(index.at(x.id).kind==(r.kind==Surface ? Open : Solid));
            plan.affectedItems.insert(r.id);
        }
        index.prune(r,list);
    }
    check();
    require(fragments.empty() && !plan.affectedItems.empty());
    source.insert(index.insertAt,extra);
    plan.stream=std::move(source);
    return plan;
}
}
