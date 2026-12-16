# dump-check

Small check that a player-supplied `libil2cpp.so` and `global-metadata.dat` load, and how many methods map to code addresses. It reads only the files you point it at and prints counts. It contains and outputs no game data beyond assembly names at runtime.

    dotnet run -c Release -- <path to libil2cpp.so> <path to global-metadata.dat>

Needs the .NET 9 SDK. Uses the Cpp2IL libraries from NuGet. The Unity version is set in `Program.cs`.
