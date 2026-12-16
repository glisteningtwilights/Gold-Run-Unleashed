using AssetRipper.Primitives;
using LibCpp2IL;

if (args.Length < 2) { Console.WriteLine("usage: DumpCheck <libil2cpp.so> <global-metadata.dat>"); return 2; }

LibCpp2IlMain.Settings.AllowManualMetadataAndCodeRegInput = false;
LibCpp2IlMain.Settings.DisableMethodPointerMapping = false;

var unity = UnityVersion.Parse("6000.0.85f2");
var sw = System.Diagnostics.Stopwatch.StartNew();
bool ok = LibCpp2IlMain.LoadFromFile(args[0], args[1], unity);
Console.WriteLine($"load ok={ok} in {sw.Elapsed.TotalSeconds:F1}s");
if (!ok) return 1;

var m = LibCpp2IlMain.TheMetadata!;
Console.WriteLine($"types={m.typeDefs.Length} methods={m.methodDefs.Length}");

int withPtr = 0;
foreach (var md in m.methodDefs)
    if (md.MethodPointer != 0) withPtr++;
Console.WriteLine($"methods with a code pointer: {withPtr} ({100.0 * withPtr / m.methodDefs.Length:F1}%)");

var perAsm = new Dictionary<string, (int types, int methods, int ptrs)>();
foreach (var t in m.typeDefs)
{
    string asm = t.DeclaringAssembly?.Name ?? "?";
    var cur = perAsm.GetValueOrDefault(asm);
    int mc = 0, pc = 0;
    foreach (var md in t.Methods ?? Array.Empty<LibCpp2IL.Metadata.Il2CppMethodDefinition>())
    {
        mc++;
        if (md.MethodPointer != 0) pc++;
    }
    perAsm[asm] = (cur.types + 1, cur.methods + mc, cur.ptrs + pc);
}
foreach (var kv in perAsm.OrderByDescending(k => k.Value.methods).Take(10))
    Console.WriteLine($"  {kv.Key,-40} types={kv.Value.types,6} methods={kv.Value.methods,7} withPtr={kv.Value.ptrs,7}");
return 0;
