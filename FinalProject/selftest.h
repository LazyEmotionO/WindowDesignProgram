#ifndef SELFTEST_H
#define SELFTEST_H

struct AppOptions;

// Feasibility self tests that need a real Windows desktop (run with --selftest):
//   screens  edge strips land on the outer monitor edges and are click-through when idle
//   uia      UI Automation can read an edit field's value (address-bar fallback)
//   net      LAN transfer over loopback: text, 1 MB and 10 MB with SHA-256 checks
// Results go to stdout and to --test-log. Returns the process exit code.
int runSelfTest(const AppOptions &options);

#endif // SELFTEST_H
