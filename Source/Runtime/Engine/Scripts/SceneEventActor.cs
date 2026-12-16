using System.Runtime.InteropServices;

namespace libe;

public interface ISceneEvent<T> where T : struct, ISceneEvent<T>
{
    static abstract int EventId { get; }
    static abstract int Schema { get; }
    static abstract T Decode(ReadOnlySpan<int> words);
}

/// <summary>Receives synchronous value events in the actor's playing scene.</summary>
public abstract class SceneEventActor : Actor
{
    private readonly Dictionary<int, Action<ReadOnlySpan<int>>> m_handlers = new();

    /// <summary>Register once per contract in BeginPlay. EndPlay releases all handlers.</summary>
    protected void Listen<T>(Action<T> handler) where T : struct, ISceneEvent<T>
    {
        ArgumentNullException.ThrowIfNull(handler);
        if (m_handlers.ContainsKey(T.EventId))
        {
            throw new InvalidOperationException($"Already listening for {typeof(T)}.");
        }

        RegisterSceneEvent(T.EventId, T.Schema);
        m_handlers.Add(T.EventId, words => handler(T.Decode(words)));
    }

    public sealed override void DeliverSceneEvent(int id, ScenePropertyPayload payload)
    {
        m_handlers[id](MemoryMarshal.Cast<byte, int>(payload.Bytes));
    }

    public sealed override void EndPlay()
    {
        m_handlers.Clear();
        OnEndPlay();
    }

    protected virtual void OnEndPlay()
    {
    }
}
