# Build Native

1. Windows

```powershell
cmake -S re2_filter -B re2_filter\build
cmake --build re2_filter\build --config Release
Copy-Item re2_filter\build\Release\re2_filter.dll native\win-x64\re2_filter.dll -Force
```

2. Linux (WSL) x64

```powershell
cmake -S re2_filter -B re2_filter/build
cmake --build re2_filter/build --config Release
mkdir -p re2_filter/build/Release/re2_filter.dll native/linux-x64
cp -f re2_filter/build/re2_filter.so native/linux-x64/
```

3. Linux arm64

```powershell
cmake -S re2_filter -B re2_filter/build
cmake --build re2_filter/build --config Release
mkdir -p re2_filter/build/Release/re2_filter.dll native/linux-arm64
cp -f re2_filter/build/re2_filter.so native/linux-arm64/
```

4. MacOS arm64

```powershell
cmake -S re2_filter -B re2_filter/build
cmake --build re2_filter/build --config Release
mkdir -p re2_filter/build/Release/re2_filter.dll native/osx-arm64
cp -f re2_filter/build/re2_filter.dylib native/osx-arm64/
```