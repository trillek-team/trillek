# No compatibility with legacy TEC assets, saves, or protocol

Trillek defines its own JSON scenes and saves (on the Framework's save module) and its own wire protocol. Legacy
protobuf assets are converted once by a throwaway script, legacy saves are unsupported, and Lua scripts are ported by
hand or dropped. Compatibility layers would stop the migration from ever finishing.

Migrating an asset keeps its content (geometry, pixels, animation, material values), not its legacy names. Files,
materials and objects take Trillek's names and snake_case, so "copy as is" in a ticket means the asset survives the
port, not that its bytes do. [Porting assets](../guides/porting-assets.md) covers converting and verifying them.

Lua scripting relies on a Lua implementation in the Framework, which is assumed to exist and is outside this work.
