// FH1-nx: analog L2/R2 from Controller ToolBox (CTB), see fh1_ctb_triggers.cpp.

#pragma once

namespace fh1nx::ctb {

// Gives the SDK's input driver the analog triggers and starts the thread that reads them (input_ctb_triggers).
void Start();
// Takes the triggers back from the input driver, then the thread ends. Safe to call twice.
void Stop();

}  // namespace fh1nx::ctb
