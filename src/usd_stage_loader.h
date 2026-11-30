#ifndef GODOT_USD_BRIDGE_USD_STAGE_LOADER_H
#define GODOT_USD_BRIDGE_USD_STAGE_LOADER_H

#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/classes/node3d.hpp>

namespace godot_usd {

class UsdStageLoader : public godot::Object {
	GDCLASS(UsdStageLoader, godot::Object)

protected:
	static void _bind_methods();
	static bool _are_plugins_registered();

public:
	// Builds a Node3D tree from the stage. The caller owns the returned root: parent it, or free it.
	// Path must be a valid res://, user://, or absolute OS filepath. Returns null on failure.
	// res:// paths only work in the editor and unexported games; USD cannot read files packed inside a PCK.
	// Relative paths are rejected because USD's ArDefaultResolver resolves them against the process's working
	// directory, which depends on how Godot was launched (pxr/usd/ar/defaultResolver.h, as of OpenUSD v26.05).
	static godot::Node3D *load(const godot::String &p_path);
};

} // namespace godot_usd

#endif // GODOT_USD_BRIDGE_USD_STAGE_LOADER_H
