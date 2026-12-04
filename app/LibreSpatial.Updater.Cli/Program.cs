// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using LibreSpatial.Updater.Cli;

// osupdate — the updater as a command line, so the release pipeline and a curious
// user exercise exactly the code the app runs. The contract lives in Cli.RunAsync.
return await Cli.RunAsync(args);
