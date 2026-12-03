using System.Reflection;
using System.Runtime.CompilerServices;

namespace libe;

internal static partial class ComponentInspectorStartup
{
    internal sealed partial class SelectionBridge
    {
        private const BindingFlags FieldFlags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;

        public override void CaptureEditState()
        {
            var target = GetEditTarget()!;
            var members = GetMembers(target.GetType());
            if (members.Length == 0)
            {
                return;
            }
            foreach (var member in members)
            {
                if (!IsSnapshotValue(member.ValueType))
                {
                    throw new InvalidOperationException($"Cannot capture '{member.Label}' of type {member.ValueType} for Undo.");
                }
            }
            SubmitEditState(new PropertySnapshot(this, members, ReadValues(target, members)));
        }

        private static bool IsScalar(Type type) => type == typeof(string) || type.IsPrimitive || type.IsEnum;

        private static bool IsSnapshotValue(Type type)
        {
            return IsScalar(type) || (type.IsValueType && type.GetFields(FieldFlags)
                .All(field => IsSnapshotValue(field.FieldType)));
        }

        private static object?[] ReadValues(Object target, Member[] members) =>
            members.Select(member => member.Read(target)).ToArray();

        private static bool SameLeaf(object? before, object? after)
        {
            return (before, after) switch
            {
                (float first, float second) => BitConverter.SingleToInt32Bits(first) == BitConverter.SingleToInt32Bits(second),
                (double first, double second) => BitConverter.DoubleToInt64Bits(first) == BitConverter.DoubleToInt64Bits(second),
                _ => Equals(before, after),
            };
        }

        private static bool SameValue(Type type, object? before, object? after)
        {
            type = Nullable.GetUnderlyingType(type) ?? type;
            return before is null || after is null || IsScalar(type)
                ? SameLeaf(before, after)
                : type.GetFields(FieldFlags).All(field => SameValue(field.FieldType, field.GetValue(before), field.GetValue(after)));
        }

        private static void CompareValues(Type type, object? before, object? after, List<FieldInfo> path, List<ValueEdit> edits)
        {
            type = Nullable.GetUnderlyingType(type) ?? type;
            if (before is null || after is null || IsScalar(type))
            {
                if (!SameLeaf(before, after))
                {
                    edits.Add(new(path.ToArray(), before, after));
                }
                return;
            }

            foreach (var field in type.GetFields(FieldFlags))
            {
                path.Add(field);
                CompareValues(field.FieldType, field.GetValue(before), field.GetValue(after), path, edits);
                path.RemoveAt(path.Count - 1);
            }
        }

        private static object? ApplyValue(object? current, ValueEdit edit, bool redo, int depth = 0)
        {
            if (depth == edit.Path.Length)
            {
                return redo ? edit.After : edit.Before;
            }
            if (current is null)
            {
                throw new InvalidOperationException("A changed struct field is no longer present.");
            }

            var field = edit.Path[depth];
            var copy = RuntimeHelpers.GetObjectValue(current);
            field.SetValue(copy, ApplyValue(field.GetValue(current), edit, redo, depth + 1));
            return copy;
        }

        private static void RestoreValues(Object target, Member[] members, object?[] desired)
        {
            // A setter can touch an earlier member. Recheck the resulting state before accepting the replay.
            for (var attempt = 0; attempt <= members.Length; ++attempt)
            {
                var wrote = false;
                for (var index = 0; index < members.Length; ++index)
                {
                    var member = members[index];
                    if (!SameValue(member.ValueType, member.Read(target), desired[index]))
                    {
                        member.Write(target, desired[index]);
                        wrote = true;
                    }
                }
                if (!wrote)
                {
                    return;
                }
            }
            throw new InvalidOperationException("The object's setters could not restore the requested property values.");
        }

        private sealed record ValueEdit(FieldInfo[] Path, object? Before, object? After);
        private sealed record MemberEdit(int Index, ValueEdit[] Values);

        private sealed class PropertySnapshot(SelectionBridge bridge, Member[] members, object?[] values)
            : InspectorScriptState
        {
            private readonly object?[] m_values = values;

            public override void CreateDelta()
            {
                var after = (PropertySnapshot)bridge.GetComparisonState()!;
                var edits = new List<MemberEdit>();
                var path = new List<FieldInfo>();
                for (var index = 0; index < members.Length; ++index)
                {
                    var values = new List<ValueEdit>();
                    CompareValues(members[index].ValueType, m_values[index], after.m_values[index], path, values);
                    if (values.Count > 0)
                    {
                        edits.Add(new(index, values.ToArray()));
                    }
                }

                if (edits.Count > 0)
                {
                    bridge.SubmitEditState(new PropertyDelta(bridge, members, edits.ToArray()));
                }
            }

            public override void Restore(bool redo) => RestoreValues(bridge.GetEditTarget()!, members, m_values);
        }

        private sealed class PropertyDelta(SelectionBridge bridge, Member[] members, MemberEdit[] edits)
            : InspectorScriptState
        {
            public override void Restore(bool redo)
            {
                var target = bridge.GetEditTarget()!;
                var original = ReadValues(target, members);
                var desired = (object?[])original.Clone();
                foreach (var edit in edits)
                {
                    foreach (var value in edit.Values)
                    {
                        desired[edit.Index] = ApplyValue(desired[edit.Index], value, redo);
                    }
                }

                try
                {
                    RestoreValues(target, members, desired);
                }
                catch (Exception error)
                {
                    try
                    {
                        RestoreValues(target, members, original);
                    }
                    catch (Exception rollback)
                    {
                        throw new AggregateException("The managed edit and its rollback failed.", error, rollback);
                    }
                    throw;
                }
            }
        }
    }
}
