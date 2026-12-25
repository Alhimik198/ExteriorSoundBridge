#include "LightScene.h"

// Adapted from SeamlessSkyrim (src/Portal/LightScene.cpp), GPL-3.0-or-later.
namespace ESB::LightScene
{
	namespace
	{
		// 0 world, 1 menu 3D, 2 and 3 free. An index without a scene registered crashed the game there,
		// so one of ours is left registered in the slot for good, and every scene we make carries it.
		// Which of the two we take is settled once, the first time one is asked for: another mod may
		// have taken one already, and overwriting its scene in the engine's array would blind it.
		std::uint32_t Slot()
		{
			static const std::uint32_t chosen = [] {
				auto& scenes = RE::BSShaderManager::State::GetSingleton().shadowSceneNode;
				for (const std::uint32_t free : { 3u, 2u }) {
					if (!scenes[free]) {
						logger::info("lights: our scene goes in slot {}", free);
						return free;
					}
				}
				// Nothing to be done but take one: without a scene in the slot the game crashes on
				// the first light of ours. Said plainly, so that the conflict can be found.
				logger::error("lights: slots 2 and 3 are both taken, by '{}' and '{}'; ours goes in 3 over the other, and that mod's lights may be lost",
					scenes[2]->name.c_str(), scenes[3]->name.c_str());
				return 3u;
			}();
			return chosen;
		}

		RE::NiPointer<RE::ShadowSceneNode>              idle;     // registered in the slot, always empty
		std::vector<RE::NiPointer<RE::ShadowSceneNode>> retired;  // for the next Create: a new one costs ~3.4 MB
		std::vector<RE::NiPointer<RE::ShadowSceneNode>> holding;  // let go with something still under them

		bool Empty(const RE::ShadowSceneNode* a_scene)
		{
			return std::ranges::none_of(a_scene->GetChildren(), [](const RE::NiPointer<RE::NiAVObject>& a_child) { return a_child != nullptr; });
		}

		// Held scenes that have emptied since go back to the pile Create draws from.
		void Sweep()
		{
			const auto moved = std::ranges::stable_partition(holding, [](const RE::NiPointer<RE::ShadowSceneNode>& a_scene) { return !Empty(a_scene.get()); });
			for (auto& scene : moved) {
				retired.push_back(std::move(scene));
			}
			holding.erase(moved.begin(), moved.end());
		}

		RE::NiPointer<RE::ShadowSceneNode> Construct()
		{
			// As the engine makes its own light scenes (Main init, AE ID 36554).
			using ctor_t = RE::ShadowSceneNode* (*)(void*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t);
			static REL::Relocation<ctor_t>     ctor{ REL::RelocationID(99686, 106320) };
			RE::NiPointer<RE::ShadowSceneNode> scene(ctor(RE::malloc(0x308), 0x100, 4, 4, 0x4000, 0x80, 0x10));
			scene->GetRuntimeData().sceneGraphIndex = static_cast<std::uint8_t>(Slot());
			scene->name = "ExteriorSoundBridgeScene";
			return scene;
		}

		template <class F>
		void ForEachLight(RE::ShadowSceneNode* a_scene, F&& a_func)
		{
			auto& data = a_scene->GetRuntimeData();
			for (auto& light : data.activeLights) {
				if (light) {
					a_func(light.get());
				}
			}
			for (auto& light : data.activeShadowLights) {
				if (light) {
					a_func(light.get());
				}
			}
		}

		void UpdateLights(RE::ShadowSceneNode* a_scene)
		{
			static REL::Relocation<void (*)(RE::ShadowSceneNode*, void*)> updateLights{ REL::RelocationID(99701, 106335) };
			static REL::Relocation<void***>                               viewer{ REL::RelocationID(528077, 415022) };
			updateLights(a_scene, *viewer ? **viewer : nullptr);
		}

		void Clear(RE::ShadowSceneNode* a_scene)
		{
			auto& data = a_scene->GetRuntimeData();
			{
				RE::BSSpinLockGuard locker(data.objectListLock);
				data.litGeometry.clear();
				data.particleNodes.clear();
				data.actorRootNodes.clear();
			}
			{
				RE::BSSpinLockGuard locker(data.lightQueueLock);
				data.lightQueueAdd.clear();
				data.lightQueueRemove.clear();
				data.unk190.clear();
			}
			// RemoveAllLights only queues, and only after the scene's first light update.
			ForEachLight(a_scene, [](RE::BSLight* a_light) { a_light->ClearGeometryList(); });
			const bool disabled = std::exchange(data.disableLightUpdate, true);
			UpdateLights(a_scene);
			a_scene->RemoveAllLights();
			UpdateLights(a_scene);
			data.disableLightUpdate = disabled;
		}

		// Collected first: RemoveLight edits the arrays being iterated.
		void TakeUnder(RE::ShadowSceneNode* a_from, const RE::NiAVObject* a_root, std::vector<RE::NiPointer<RE::BSLight>>& a_taken)
		{
			std::vector<RE::NiPointer<RE::BSLight>> lit;
			ForEachLight(a_from, [&](RE::BSLight* a_light) {
				if (LightUnder(a_light, a_root)) {
					lit.emplace_back(a_light);
				}
			});
			for (auto& light : lit) {
				a_from->RemoveLight(light);
				a_taken.push_back(light);
			}
			auto&               data = a_from->GetRuntimeData();
			RE::BSSpinLockGuard locker(data.lightQueueLock);
			auto&               queue = data.lightQueueAdd;
			for (auto it = queue.begin(); it != queue.end();) {
				if (*it && LightUnder(it->get(), a_root)) {
					a_taken.push_back(*it);
					it = queue.erase(it);
				} else {
					++it;
				}
			}
		}
	}

	bool LightUnder(const RE::BSLight* a_light, const RE::NiAVObject* a_ancestor)
	{
		for (const RE::NiAVObject* node = a_light->light.get(); node; node = node->parent) {
			if (node == a_ancestor) {
				return true;
			}
		}
		return false;
	}

	RE::NiPointer<RE::ShadowSceneNode> Create()
	{
		if (!idle) {
			idle = Construct();
			static REL::Relocation<void (*)(std::uint32_t, RE::ShadowSceneNode*)> registerScene{ REL::RelocationID(98982, 105635) };
			registerScene(Slot(), idle.get());
		}
		if (!retired.empty()) {
			auto scene = std::move(retired.back());
			retired.pop_back();
			return scene;
		}
		return Construct();
	}

	void Retire(RE::NiPointer<RE::ShadowSceneNode> a_scene)
	{
		// What was held back before may have emptied since: the engine lets go of a borrowed node
		// in its own time. Without this they only ever piled up, ~3.4 MB each, unsaid.
		Sweep();
		if (!a_scene) {
			return;
		}
		Clear(a_scene.get());
		if (Empty(a_scene.get())) {
			retired.push_back(std::move(a_scene));
			return;
		}
		holding.push_back(std::move(a_scene));
		logger::warn("lights: a scene was let go with something still under it and can't be reused yet, {} held", holding.size());
	}

	void Forget()
	{
		Sweep();
		if (!holding.empty() || !retired.empty()) {
			logger::info("lights: {} scene(s) let go, {} still with something under them", retired.size(), holding.size());
		}
		holding.clear();
		retired.clear();
	}

	int Adopt(RE::ShadowSceneNode* a_scene)
	{
		std::vector<RE::NiPointer<RE::BSLight>> taken;
		for (auto* engineScene : RE::BSShaderManager::State::GetSingleton().shadowSceneNode) {
			if (engineScene && engineScene != a_scene) {
				TakeUnder(engineScene, a_scene, taken);
			}
		}
		if (taken.empty()) {
			return 0;
		}
		std::unordered_set<const RE::NiLight*> known;
		ForEachLight(a_scene, [&](RE::BSLight* a_light) { known.insert(a_light->light.get()); });
		for (auto& light : a_scene->GetRuntimeData().lightQueueAdd) {
			if (light) {
				known.insert(light->light.get());
			}
		}
		int moved = 0;
		for (auto& light : taken) {
			if (known.insert(light->light.get()).second) {
				a_scene->AddLight(light.get());
				++moved;
			}
		}
		return moved;
	}

	void Drop(const RE::NiAVObject* a_root)
	{
		if (!a_root) {
			return;
		}
		std::vector<RE::NiPointer<RE::BSLight>> taken;
		for (auto* engineScene : RE::BSShaderManager::State::GetSingleton().shadowSceneNode) {
			if (engineScene) {
				TakeUnder(engineScene, a_root, taken);
			}
		}
	}

	std::vector<RE::NiPointer<RE::BSLight>> WorldLights()
	{
		std::vector<RE::NiPointer<RE::BSLight>> lights;
		if (auto* world = RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0]) {
			ForEachLight(world, [&](RE::BSLight* a_light) { lights.emplace_back(a_light); });
		}
		return lights;
	}
}
