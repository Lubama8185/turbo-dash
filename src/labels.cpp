// Skip unchanged text: GD and other mods set label text every frame (e.g. the
// percentage counter), and each call rebuilds every letter sprite. When the
// new text is identical to what the label already shows, the rebuild would
// produce exactly the same result, so it is skipped.
#include "abtest.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CCLabelBMFont.hpp>

#include <cstring>

using namespace geode::prelude;

namespace {
	bool g_labelCache = false;
}

class $modify(TurboLabel, CCLabelBMFont) {
	void setString(char const* newString, bool needUpdateLabel) {
		if (g_labelCache && needUpdateLabel && newString) {
			auto current = this->getString();
			// Only skip when the label already has children (it was built before)
			// so a label is never left without its letters.
			if (current && this->getChildrenCount() > 0 && std::strcmp(current, newString) == 0) {
				return;
			}
		}
		CCLabelBMFont::setString(newString, needUpdateLabel);
	}
};

$on_mod(Loaded) {
	g_labelCache = Mod::get()->getSettingValue<bool>("label-cache");
	if (g_labelCache) turbo::ab::offer(turbo::ab::Text, [](bool on) { g_labelCache = on; });
	log::info("Skip unchanged text: {}", g_labelCache ? "on" : "off");
}
