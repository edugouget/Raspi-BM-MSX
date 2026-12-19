// MSXPi: versao reduzida de imgui/Shortcuts.hh (atalhos da GUI ImGui).
// No bare-metal nao ha ImGui; mantemos so a interface usada por SettingsConfig.
#ifndef SHORTCUTS_HH
#define SHORTCUTS_HH

#include <cstdint>
#include <optional>
#include <string_view>

namespace openmsx {

[[nodiscard]] inline std::optional<int> parseKeyChord(std::string_view) { return std::nullopt; }

class Shortcuts
{
public:
	enum class ID : uint8_t { NUM, INVALID = NUM };
	enum class Type : uint8_t { LOCAL, GLOBAL, ALWAYS_LOCAL, ALWAYS_GLOBAL };
	struct Shortcut {
		int keyChord = 0;
		Type type = Type::LOCAL;
		[[nodiscard]] bool operator==(const Shortcut& other) const = default;
	};

	void setDefaultShortcuts() {}
	void setShortcut(ID, const Shortcut&) {}
	template<typename XmlStream> void saveShortcuts(XmlStream&) const {}
	[[nodiscard]] static std::optional<ID> parseShortcutName(std::string_view) { return std::nullopt; }
	[[nodiscard]] static std::optional<Type> parseType(std::string_view) { return std::nullopt; }
};

} // namespace openmsx

#endif
