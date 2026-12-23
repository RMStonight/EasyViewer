#pragma once
#include "cad/StepImport.h"

namespace rcv {
// Append a world-space occurrence during import. A part with several solids
// becomes a tree parent, with one independently displayable leaf per solid.
void appendSelectableBodies(Document& doc, Occurrence part);
}
