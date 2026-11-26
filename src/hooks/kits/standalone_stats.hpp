// The stats collector (standalone_stats.cpp; docs/LAUNCHER.md, "Stats"). Nothing happens without OT_STATS_FILE.
#pragma once

namespace opentony::kitdll {

void stats_each_poll();   // every input poll (from options_each_poll): installs the collector at the first, then feeds it what the game's memory says (reads only)
void stats_shutdown();    // the program ends: a visit still open is written

}  // namespace opentony::kitdll
