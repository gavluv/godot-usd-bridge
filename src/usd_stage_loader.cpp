#include "usd_stage_loader.h"
#include "translate/stage_import.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/core/error_macros.hpp>
#include <godot_cpp/classes/project_settings.hpp>

#include <pxr/base/plug/registry.h>
#include <pxr/usd/usd/stage.h>

using namespace godot;

namespace godot_usd {

void UsdStageLoader::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("load", "path"), &UsdStageLoader::load);
}

bool UsdStageLoader::_are_plugins_registered() {
	return PXR_NS::PlugRegistry::GetInstance().GetPluginWithName("usd") != nullptr;
}

Node3D *UsdStageLoader::load(const String &p_path) {
	if (!_are_plugins_registered()) {
		ERR_PRINT("USD plugins are not registered; cannot load stage");
		return nullptr;
	}

	String abs_path = ProjectSettings::get_singleton()->globalize_path(p_path);

	if (abs_path.is_relative_path()) {
		ERR_PRINT("Path to USD stage must be a valid res://, user://, or absolute OS path: '" + p_path + "'");
		return nullptr;
	}

	auto stage = PXR_NS::UsdStage::Open(abs_path.utf8().get_data());
	if (stage == nullptr) {
		String err = "Failed to open USD stage: '" + p_path + "'";

		if (p_path != abs_path) {
			err += " (resolved to '" + abs_path + "')";
		}

		if (p_path.begins_with("res://")) {
			err += ". If this is an exported game, USD can't read res:// files packed into its PCK.";
		}
		ERR_PRINT(err);
		return nullptr;
	}

	auto root = translate::import_stage(stage);
	return root;
}

} // namespace godot_usd
