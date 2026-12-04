// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
namespace LibreSpatial.Tray;

/// <summary>A transport that must never be used: the check it guards is about refusing early.</summary>
internal sealed class CountingHandler : HttpMessageHandler
{
    public int Calls { get; private set; }

    protected override Task<HttpResponseMessage> SendAsync(
        HttpRequestMessage request, CancellationToken cancellationToken)
    {
        Calls++;
        throw new AssertionFailed("this check must not reach the network");
    }
}

internal sealed class AssertionFailed(string message) : Exception(message);
