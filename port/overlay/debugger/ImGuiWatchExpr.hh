// MSXPi: apenas a estrutura WatchExpr de imgui/ImGuiWatchExpr.hh (o Debugger
// a usa para os comandos 'debug watch_expr'); sem a parte grafica.
#ifndef IMGUI_WATCH_EXPR_HH
#define IMGUI_WATCH_EXPR_HH

#include "TclObject.hh"
#include "strCat.hh"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openmsx {

class ImGuiWatchExpr
{
public:
	struct WatchExpr {
		static constexpr std::string_view prefix = "we#";

		WatchExpr() : id(++lastId) {}
		WatchExpr(std::string description_, std::string exprStr_, TclObject format_)
			: id(++lastId)
			, description(std::move(description_))
			, exprStr(std::move(exprStr_))
			, format(std::move(format_)) {}

		[[nodiscard]] unsigned getId() const { return id; }
		[[nodiscard]] std::string getIdStr() const { return strCat(prefix, id); }
		[[nodiscard]] const auto& getDescription() const { return description; }
		[[nodiscard]] const auto& getExpression()  const { return exprStr; }
		[[nodiscard]] const auto& getFormat()      const { return format; }
		void setDescription(const TclObject& d) { description = d.getString(); }
		void setExpression (const TclObject& e) { exprStr = e.getString(); expression.reset(); }
		void setFormat     (const TclObject& f) { format = f.getString(); }

		unsigned id = 0;
		std::string description;
		std::string exprStr;
		std::optional<TclObject> expression;
		TclObject format;

		static inline unsigned lastId = 0;
	};
};

} // namespace openmsx

#endif
