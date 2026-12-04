// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Loads the APO we displaced. Microsoft's "Combine custom and Windows APOs" contract:
// the wrapper instantiates the same class through the same AudioEngine registration the
// audio engine used, hands it the identical init block, and never owns its lifetime past
// UnlockForProcess. A missing or failing child is not an error for the stream.
#pragma once

#include <windows.h>

#include <audioenginebaseapo.h>

#include <string>

#include "chain_parse.h"

namespace librespatial {

struct ChildPaths {
    std::wstring endpoint_guid;  // which OriginalAPO record was used, for the log
    std::wstring clsid;          // normalized CLSID text, empty when nothing is displaced
    std::wstring dll_path;       // AudioEngine DllPath; empty means CoCreateInstance only
    std::wstring via;            // "device" | "single" | "env"
};

struct ChildApo {
    IAudioProcessingObject* apo = nullptr;
    IAudioProcessingObjectConfiguration* config = nullptr;
    HNSTIME latency = 0;
    HMODULE module = nullptr;  // kept alive while apo/config are referenced
    bool locked = false;
};

// Resolves what to chain to. Non-RT: registry + env reads only.
bool ResolveChildPaths(const void* init_data, UINT32 init_size, ChildPaths* out);

// LoadLibrary + DllGetClassObject (preferred: the proxy APO has no HKCR\CLSID entry),
// falling back to CoCreateInstance. Calls the child's Initialize with the caller's block.
bool CreateChildApo(const ChildPaths& paths, UINT32 init_size, BYTE* init_data, ChildApo* out);

void ReleaseChildApo(ChildApo* child);

}  // namespace librespatial
