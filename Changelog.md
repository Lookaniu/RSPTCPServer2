# Changelog

### 2026.12.05, Version 0.0.1
```
- CMake up to current standards
- Removed all WIN32 dependentcies (Linux only approach)
- Minor code refactoring
```

### 2026.12.05, Version 0.0.2
```
- Output refactoring and code formatting
```

### 2026.12.05, Version 0.0.3
```
- Code refactoring
- Draft version of HDR mode set
```

### 2026.12.06, Version 0.0.4
```
- Added the NetworkServer application path with configuration validation and graceful signal handling
- Added RTL-TCP client sessions with receiver I/Q streaming, command handling, and sample queue
- Added a dummy receiver and protocol test client, including command testing support
- Added client disconnect and server session logging
- Propagated receiver failures to active sessions and added a regression test
- Updated logger messages to omit trailing newlines
```