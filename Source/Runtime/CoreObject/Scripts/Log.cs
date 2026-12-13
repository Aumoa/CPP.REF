namespace libe;

/// <summary>Writes to the engine's process log from any thread during an active binding session.</summary>
public static unsafe class Log
{
    private enum Level : uint
    {
        Info,
        Warning,
        Error,
    }

    // A managed callback may wait for a worker while holding the object runtime gate.
    // Use a separate gate to drain log writers before the host can unload the API.
    private static readonly object s_gate = new();
    private static delegate* unmanaged[Cdecl]<uint, char*, uint, char*, uint, void> s_writer;

    public static void Info(string message, string category = "Game") => Write(Level.Info, message, category);
    public static void Warning(string message, string category = "Game") => Write(Level.Warning, message, category);
    public static void Error(string message, string category = "Game") => Write(Level.Error, message, category);

    internal static void SetWriter(delegate* unmanaged[Cdecl]<uint, char*, uint, char*, uint, void> writer)
    {
        lock (s_gate)
        {
            s_writer = writer;
        }
    }

    private static void Write(Level level, string message, string category)
    {
        ArgumentNullException.ThrowIfNull(message);
        ArgumentNullException.ThrowIfNull(category);
        lock (s_gate)
        {
            if (s_writer == null)
            {
                throw new InvalidOperationException("Logging requires an active native binding session.");
            }

            fixed (char* text = message)
            fixed (char* name = category)
            {
                s_writer((uint)level, text, (uint)message.Length, name, (uint)category.Length);
            }
        }
    }
}
