// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Unit cover for the pure parsers the chain depends on: the values they read come straight
// from registry text written by another program, so every branch is a trust boundary.

#include <cstdio>
#include <string>

#include "apo_format.h"
#include "chain_parse.h"

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++g_failures;
    }
}

void ExpectText(const std::wstring& actual, const wchar_t* expected, const char* what) {
    if (actual != expected) {
        std::printf("FAIL %s: got '%ls' want '%ls'\n", what, actual.c_str(), expected);
        ++g_failures;
    }
}

void TestNormalizeClsid() {
    std::wstring out;
    Check(librespatial::NormalizeClsidText(L"{C9453E73-8C5C-4463-9984-AF8BAB2F5447}", &out), "clsid braced");
    ExpectText(out, L"{c9453e73-8c5c-4463-9984-af8bab2f5447}", "clsid braced lowercased");

    Check(librespatial::NormalizeClsidText(L"c9453e73-8c5c-4463-9984-af8bab2f5447", &out), "clsid bare");
    ExpectText(out, L"{c9453e73-8c5c-4463-9984-af8bab2f5447}", "clsid bare braced");

    Check(librespatial::NormalizeClsidText(L"{C9453E73-8C5C-4463-9984-AF8BAB2F5447}  ", &out),
          "clsid trailing space");
    ExpectText(out, L"{c9453e73-8c5c-4463-9984-af8bab2f5447}", "clsid trailing space trimmed");

    Check(!librespatial::NormalizeClsidText(L"", &out), "clsid empty rejected");
    Check(!librespatial::NormalizeClsidText(L"{not-a-guid}", &out), "clsid garbage rejected");
    Check(!librespatial::NormalizeClsidText(nullptr, &out), "clsid null rejected");
}

void TestEndpointIdToKey() {
    std::wstring out;
    Check(librespatial::EndpointIdToKey(
              L"{0.0.0.00000000}.{1f2e3d4c-5b6a-4789-8abc-def012345678}", &out), "endpoint ok");
    ExpectText(out, L"{1f2e3d4c-5b6a-4789-8abc-def012345678}", "endpoint guid extracted");

    Check(librespatial::EndpointIdToKey(
              L"{0.0.1.00000000}.{1f2e3d4c-5b6a-4789-8abc-def012345678}", &out), "endpoint capture");
    ExpectText(out, L"{1f2e3d4c-5b6a-4789-8abc-def012345678}", "endpoint capture guid");

    Check(!librespatial::EndpointIdToKey(L"Speakers", &out), "endpoint no prefix rejected");
    Check(!librespatial::EndpointIdToKey(nullptr, &out), "endpoint null rejected");
}

void TestSplitRecord() {
    std::wstring slot, clsid, backup;

    Check(librespatial::SplitOriginalApoRecord(
              L"efx|{C9453E73-8C5C-4463-9984-AF8BAB2F5447}|C:\\ProgramData\\LibreSpatial\\backup\\efx.reg",
              &slot, &clsid, &backup), "record ok");
    ExpectText(slot, L"efx", "record slot");
    ExpectText(clsid, L"{c9453e73-8c5c-4463-9984-af8bab2f5447}", "record clsid normalized");
    ExpectText(backup, L"C:\\ProgramData\\LibreSpatial\\backup\\efx.reg", "record backup path");

    Check(librespatial::SplitOriginalApoRecord(L"sfx|{7F3C1A52-9B21-4A11-8E5E-2C44911D6AE0}|",
                                              &slot, &clsid, &backup), "record empty backup ok");
    ExpectText(slot, L"sfx", "record empty backup slot");
    ExpectText(backup, L"", "record empty backup path");

    Check(!librespatial::SplitOriginalApoRecord(L"", &slot, &clsid, &backup), "record empty rejected");
    Check(!librespatial::SplitOriginalApoRecord(L"efx", &slot, &clsid, &backup), "record one field rejected");
    Check(!librespatial::SplitOriginalApoRecord(L"efx|{not-a-guid}|x", &slot, &clsid, &backup),
          "record bad clsid rejected");
}

void TestFloat32Pcm() {
    WAVEFORMATEX plain{};
    plain.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    plain.nChannels = 2;
    plain.nSamplesPerSec = 48000;
    plain.wBitsPerSample = 32;
    plain.nBlockAlign = 8;
    plain.nAvgBytesPerSec = 384000;
    Check(librespatial::IsFloat32Pcm(&plain), "float32 plain accepted");

    WAVEFORMATEX pcm = plain;
    pcm.wFormatTag = WAVE_FORMAT_PCM;
    Check(!librespatial::IsFloat32Pcm(&pcm), "PCM tag refused");

    WAVEFORMATEX short_float = plain;
    short_float.wBitsPerSample = 16;
    Check(!librespatial::IsFloat32Pcm(&short_float), "16-bit float refused");

    Check(!librespatial::IsFloat32Pcm(nullptr), "null format refused");

    WAVEFORMATEXTENSIBLE ext{};
    ext.Format = plain;
    ext.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    ext.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    ext.Samples.wValidBitsPerSample = 32;
    ext.dwChannelMask = 3;
    ext.SubFormat = librespatial::detail::FloatSubFormat();
    Check(librespatial::IsFloat32Pcm(&ext.Format), "float32 EXTENSIBLE accepted");

    WAVEFORMATEXTENSIBLE zero_valid = ext;
    zero_valid.Samples.wValidBitsPerSample = 0;
    Check(librespatial::IsFloat32Pcm(&zero_valid.Format),
          "EXTENSIBLE with wValidBitsPerSample 0 accepted (means all bits valid)");

    WAVEFORMATEXTENSIBLE twenty_four = ext;
    twenty_four.Samples.wValidBitsPerSample = 24;
    Check(!librespatial::IsFloat32Pcm(&twenty_four.Format),
          "EXTENSIBLE with 24 valid bits refused");

    WAVEFORMATEXTENSIBLE pcm_sub = ext;
    pcm_sub.SubFormat = {0x00000001, 0x0000, 0x0010,
                         {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
    Check(!librespatial::IsFloat32Pcm(&pcm_sub.Format), "EXTENSIBLE with PCM subformat refused");

    WAVEFORMATEXTENSIBLE truncated = ext;
    truncated.Format.cbSize = 0;
    Check(!librespatial::IsFloat32Pcm(&truncated.Format),
          "EXTENSIBLE without room for the extension refused");
}

// The exact bytes app/LibreSpatial.Tray writes (UTF-8, no BOM, camelCase, no newline). The
// two sides are deliberately not shared code, so this table is the contract test between them.
void TestBypassFlag() {
    bool value = true;
    Check(librespatial::ParseBypassFlagText("{\"schemaVersion\":1,\"bypass\":false}", &value) && !value,
          "tray bytes: bypass false");
    value = false;
    Check(librespatial::ParseBypassFlagText("{\"schemaVersion\":1,\"bypass\":true}", &value) && value,
          "tray bytes: bypass true");
    value = true;
    Check(librespatial::ParseBypassFlagText("{\"bypass\": true }", &value) && value,
          "spaces around the value accepted");
    value = false;
    Check(!librespatial::ParseBypassFlagText("{\"bypass\":\"true\"}", &value),
          "quoted string is not a boolean");
    Check(!librespatial::ParseBypassFlagText("{\"bypass\":truer}", &value),
          "truer is not true");
    Check(!librespatial::ParseBypassFlagText("{\"bypass\":}", &value), "missing value refused");
    Check(!librespatial::ParseBypassFlagText("{\"schemaVersion\":1}", &value), "missing key refused");
    Check(!librespatial::ParseBypassFlagText("", &value), "empty file refused");
    Check(!librespatial::ParseBypassFlagText("{\"bypass\":false}", nullptr), "null output refused");
}

}  // namespace

int main() {
    TestNormalizeClsid();
    TestEndpointIdToKey();
    TestSplitRecord();
    TestFloat32Pcm();
    TestBypassFlag();
    if (g_failures != 0) {
        std::printf("chain unit: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("chain unit: all checks passed\n");
    return 0;
}
