#include "core/Visibility.h"

#include <iostream>
#include <stdexcept>

namespace {
void check(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

void testVisibility() {
    rcv::Visibility state;
    state.reset({-1, 0, 0, 2, 2, -1});
    check(state.children(-1) == QVector<int>{0, 5} && state.row(4).position == 1,
          "incorrect root or child row index");
    check(state.leaves({-1, 0, 2, 4, 99}) == QSet<int>{1, 3, 4}, "subtree overlap");
    state.setVisible({1}, false);
    check(state.row(0).check == Qt::PartiallyChecked && state.row(2).check == Qt::Checked,
          "parent aggregation");
    check(state.isolate({2}) && state.hidden() == QSet<int>{1, 5}, "isolate subtree");
    check(state.isolate({4}) && state.hidden() == QSet<int>{1, 3, 5}, "nested isolation");
    check(state.row(2).check == Qt::PartiallyChecked, "mixed siblings");
    check(!state.isolate({3}) && state.visibleCount() == 1, "hidden target");
    state.setVisible({1}, true);
    state.restoreIsolation();
    check(!state.isolated() && state.hidden() == QSet<int>{1}, "first snapshot was lost");
    state.toggleTransparent({4});
    check(state.transparent() == QSet<int>{4}, "transparent sibling leak");
    state.toggleTransparent({4});
    check(state.transparent().isEmpty(), "opaque restore");
    state.setVisible({2}, false);
    check(state.row(0).check == Qt::Unchecked && state.row(5).check == Qt::Checked,
          "subtree hide");
    state.isolate({5});
    state.showAll();
    state.restoreIsolation();
    check(state.visibleCount() == 4 && state.row(0).check == Qt::Checked, "show all");
    state.toggleTransparent({2});
    state.isolate({3});
    rcv::Visibility split;
    split.reset({-1, 0, 1, 1, 0, 0, -1});
    split.inheritHidden(state, {{1,1},{3,4},{4,5},{5,6}});
    check(split.isolated() && split.hidden() == QSet<int>{2,3,5,6}, "isolation after body split");
    split.restoreIsolation();
    check(split.hidden().isEmpty() && split.transparent().isEmpty(), "provisional state leaked");
    state.reset({-1});
    check(state.transparent().isEmpty() && state.hidden().isEmpty()
          && !state.isolated() && state.visibleCount() == 1, "document reset");
}
} // namespace

int main() {
    try {
        testVisibility();
        std::cout << "Passed hierarchy, visibility, isolation and transparency tests\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
