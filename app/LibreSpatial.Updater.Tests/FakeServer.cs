// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Text;

namespace LibreSpatial.Updater.Tests;

internal sealed record CannedResponse(int Status, string Body, (string Name, string Value)[] Headers)
{
    public static CannedResponse Json(string body, string etag = "") =>
        new(200, body, etag.Length == 0 ? [] : [("ETag", etag)]);

    public byte[] ToBytes()
    {
        var reason = Status switch
        {
            200 => "OK",
            304 => "Not Modified",
            403 => "Forbidden",
            404 => "Not Found",
            429 => "Too Many Requests",
            _ => "Status",
        };

        var head = new StringBuilder();
        head.Append("HTTP/1.1 ").Append(Status).Append(' ').Append(reason).Append("\r\n");
        head.Append("Content-Length: ")
            .Append(Status == 304 ? 0 : Encoding.UTF8.GetByteCount(Body))
            .Append("\r\n");
        head.Append("Connection: close\r\n");
        foreach (var (name, value) in Headers)
            head.Append(name).Append(": ").Append(value).Append("\r\n");
        head.Append("\r\n");
        if (Status != 304)
            head.Append(Body);
        return Encoding.UTF8.GetBytes(head.ToString());
    }
}

/// <summary>
/// A one-request-at-a-time HTTP server on loopback. TcpListener rather than
/// HttpListener so the tests run without an administrative URL reservation.
/// </summary>
internal sealed class FakeServer : IAsyncDisposable
{
    private readonly TcpListener _listener;
    private readonly BlockingCollection<CannedResponse> _queue = new();
    private readonly CancellationTokenSource _cts = new();
    private readonly Task _loop;
    private int _requests;

    public string BaseUrl { get; }
    public int Requests => Volatile.Read(ref _requests);
    public string LastRequest { get; private set; } = "";

    public FakeServer()
    {
        _listener = new TcpListener(IPAddress.Loopback, 0);
        _listener.Start();
        var port = ((IPEndPoint)_listener.LocalEndpoint).Port;
        BaseUrl = $"http://127.0.0.1:{port}";
        _loop = Task.Run(AcceptLoopAsync);
    }

    public FakeServer Respond(int status, string body, params (string, string)[] headers)
    {
        _queue.Add(new CannedResponse(status, body, headers));
        return this;
    }

    public FakeServer RespondJson(string body, string etag = "") => Respond(200, body, etag.Length == 0 ? [] : [("ETag", etag)]);

    private async Task AcceptLoopAsync()
    {
        try
        {
            while (!_cts.IsCancellationRequested)
            {
                using var client = await _listener.AcceptTcpClientAsync(_cts.Token).ConfigureAwait(false);
                await HandleAsync(client).ConfigureAwait(false);
            }
        }
        catch (OperationCanceledException)
        {
            // expected on dispose
        }
        catch (ObjectDisposedException)
        {
            // expected on dispose
        }
    }

    private async Task HandleAsync(TcpClient client)
    {
        Interlocked.Increment(ref _requests);
        using var stream = client.GetStream();

        var request = new StringBuilder();
        var buffer = new byte[4096];
        while (!request.ToString().Contains("\r\n\r\n", StringComparison.Ordinal))
        {
            var read = await stream.ReadAsync(buffer, _cts.Token).ConfigureAwait(false);
            if (read <= 0)
                break;
            request.Append(Encoding.ASCII.GetString(buffer, 0, read));
        }
        LastRequest = request.ToString();

        var response = _queue.TryTake(out var canned)
            ? canned
            : new CannedResponse(404, "{\"message\":\"Not Found\"}", []);

        var bytes = response.ToBytes();
        await stream.WriteAsync(bytes, _cts.Token).ConfigureAwait(false);
        await stream.FlushAsync(_cts.Token).ConfigureAwait(false);
    }

    public async ValueTask DisposeAsync()
    {
        _cts.Cancel();
        _listener.Stop();
        try
        {
            await _loop.ConfigureAwait(false);
        }
        catch (OperationCanceledException)
        {
            // fine
        }
        _queue.Dispose();
        _cts.Dispose();
    }
}

/// <summary>
/// Points every request at the fake server while keeping the path, the query and
/// every header the code under test set — so the tests exercise the real URL
/// construction, the real ETag handling and the real status-code mapping offline.
/// </summary>
internal sealed class RewritingHandler : DelegatingHandler
{
    private readonly FakeServer _server;

    public RewritingHandler(FakeServer server) : base(new SocketsHttpHandler()) => _server = server;

    protected override Task<HttpResponseMessage> SendAsync(
        HttpRequestMessage request, CancellationToken cancellationToken)
    {
        var target = new Uri(_server.BaseUrl + request.RequestUri!.PathAndQuery);
        var rewritten = new HttpRequestMessage(request.Method, target);
        foreach (var header in request.Headers)
            rewritten.Headers.TryAddWithoutValidation(header.Key, header.Value);
        return base.SendAsync(rewritten, cancellationToken);
    }
}
