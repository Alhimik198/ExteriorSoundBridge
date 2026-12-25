#pragma once

// The private scene the street hangs under: never drawn, only keeps the street's lights and
// geometry out of the interior's world scene.
// Adapted from SeamlessSkyrim (src/Portal/LightScene), GPL-3.0-or-later.
namespace ESB::LightScene
{
	RE::NiPointer<RE::ShadowSceneNode> Create();
	// Everything kept for reuse let go: the world is being torn down. The scene registered in the
	// engine's slot stays, as an index with nothing in it crashes the game.
	void                               Forget();
	void                               Retire(RE::NiPointer<RE::ShadowSceneNode> a_scene);
	// Lights the engine created for anything under a_scene, out of its own scenes and into ours.
	int                                Adopt(RE::ShadowSceneNode* a_scene);

	// The lights under a_root taken out of the engine's scenes for good.
	void                               Drop(const RE::NiAVObject* a_root);

	std::vector<RE::NiPointer<RE::BSLight>> WorldLights();
	bool                                    LightUnder(const RE::BSLight* a_light, const RE::NiAVObject* a_ancestor);
}
