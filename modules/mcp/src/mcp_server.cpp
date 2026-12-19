#include <coil/automation/automation_service.hpp>
#include <coil/core/automation.hpp>
#include <coil/core/command_router.hpp>
#include <coil/core/property_store.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/foundation/value.hpp>
#include <coil/json/json.hpp>
#include <coil/mcp/mcp_server.hpp>
#include <coil/platform/input_source.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace coil::mcp {

namespace {

using foundation::Value;
using Map = Value::Map;
using Array = Value::Array;

/// JSON-RPC error codes.
constexpr std::int64_t kParseError = -32700;
constexpr std::int64_t kInvalidRequest = -32600;
constexpr std::int64_t kMethodNotFound = -32601;
constexpr std::int64_t kInvalidParams = -32602;

/// The names of platform::Key, in its order.
constexpr std::array<std::string_view, 68> kKeyNames{
    "A",      "B",       "C",      "D",      "E",      "F",         "G",        "H",      "I",
    "J",      "K",       "L",      "M",      "N",      "O",         "P",        "Q",      "R",
    "S",      "T",       "U",      "V",      "W",      "X",         "Y",        "Z",      "Digit0",
    "Digit1", "Digit2",  "Digit3", "Digit4", "Digit5", "Digit6",    "Digit7",   "Digit8", "Digit9",
    "F1",     "F2",      "F3",     "F4",     "F5",     "F6",        "F7",       "F8",     "F9",
    "F10",    "F11",     "F12",    "Enter",  "Escape", "Backspace", "Tab",      "Space",  "Left",
    "Right",  "Up",      "Down",   "Home",   "End",    "PageUp",    "PageDown", "Insert", "Delete",
    "Shift",  "Control", "Alt",    "Super",  "?"};

Value text(std::string_view value) {
    return Value{std::string{value}};
}

Value whole(std::int64_t value) {
    return Value{value};
}

/// A JSON Schema of an object with `properties`, of which `required` must be given.
Value objectSchema(Map properties, const std::vector<std::string_view>& required = {}) {
    Array names;
    for (const std::string_view name : required) {
        names.push_back(text(name));
    }
    return Value{Map{{"type", text("object")},
                     {"properties", Value{std::move(properties)}},
                     {"required", Value{std::move(names)}}}};
}

Value property(std::string_view type, std::string_view description) {
    return Value{Map{{"type", text(type)}, {"description", text(description)}}};
}

Value rect(Rect bounds) {
    return Value{Array{Value{static_cast<double>(bounds.left())},
                       Value{static_cast<double>(bounds.top())},
                       Value{static_cast<double>(bounds.size.width)},
                       Value{static_cast<double>(bounds.size.height)}}};
}

Value stateOf(const core::AutomationState& state) {
    Array flags;
    const auto flag = [&flags](bool on, std::string_view name) {
        if (on) {
            flags.push_back(text(name));
        }
    };
    flag(!state.enabled, "disabled");
    flag(state.focused, "focused");
    flag(state.selected, "selected");
    flag(state.expanded, "expanded");
    flag(state.checked, "checked");
    flag(state.busy, "busy");
    flag(state.hidden, "hidden");
    flag(state.sensitive, "sensitive");
    return Value{std::move(flags)};
}

Value valueOf(const core::AutomationValue& value) {
    if (const auto* words = std::get_if<std::string>(&value)) {
        return text(*words);
    }
    if (const auto* number = std::get_if<double>(&value)) {
        return Value{*number};
    }
    if (const auto* flag = std::get_if<bool>(&value)) {
        return Value{*flag};
    }
    return Value{};
}

/// A tool's result: `content` as text, or the error it came to.
Value toolResult(const Expected<Value>& outcome) {
    if (!outcome) {
        return Value{Map{
            {"content",
             Value{Array{Value{Map{
                 {"type", text("text")},
                 {"text", text(std::format("{}: {}", foundation::toString(outcome.error().code()),
                                           outcome.error().message()))}}}}}},
            {"isError", Value{true}}}};
    }
    // An image comes ready; anything else is written as JSON text.
    if (outcome->at("type").valueOr(std::string{}) == "image") {
        return Value{Map{{"content", Value{Array{*outcome}}}}};
    }
    return Value{
        Map{{"content", Value{Array{Value{Map{{"type", text("text")},
                                              {"text", text(json::serialize(*outcome))}}}}}},
            {"structuredContent",
             outcome->as<Map>() != nullptr ? *outcome : Value{Map{{"result", *outcome}}}}}};
}

Value rpcError(const Value& id, std::int64_t code, std::string_view message) {
    return Value{Map{{"jsonrpc", text("2.0")},
                     {"id", id},
                     {"error", Value{Map{{"code", whole(code)}, {"message", text(message)}}}}}};
}

std::optional<automation::ActionKind> actionNamed(std::string_view name) {
    using automation::ActionKind;
    constexpr std::array<std::pair<std::string_view, ActionKind>, 9> kActions{{
        {"click", ActionKind::Click},
        {"double_click", ActionKind::DoubleClick},
        {"right_click", ActionKind::RightClick},
        {"focus", ActionKind::Focus},
        {"type", ActionKind::Type},
        {"key", ActionKind::Key},
        {"scroll", ActionKind::Scroll},
        {"hover", ActionKind::Hover},
        {"drag_to", ActionKind::DragTo},
    }};
    for (const auto& [known, kind] : kActions) {
        if (known == name) {
            return kind;
        }
    }
    return std::nullopt;
}

std::string window(const Value& arguments) {
    return arguments.at("window").valueOr(std::string{});
}

float number(const Value& value) {
    if (const auto* whole = value.as<std::int64_t>()) {
        return static_cast<float>(*whole);
    }
    return static_cast<float>(value.valueOr(0.0));
}

/// The point at `x` and `y` of `arguments`, if both are numbers.
std::optional<Point> pointAt(const Value& arguments, std::string_view x, std::string_view y) {
    const auto given = [](const Value& value) {
        return value.as<std::int64_t>() != nullptr || value.as<double>() != nullptr;
    };
    if (!given(arguments.at(x)) || !given(arguments.at(y))) {
        return std::nullopt;
    }
    return Point{.x = number(arguments.at(x)), .y = number(arguments.at(y))};
}

/// The modifiers named in `arguments`' "modifiers".
platform::KeyModifiers modifiersIn(const Value& arguments) {
    platform::KeyModifiers held;
    if (const auto* modifiers = arguments.at("modifiers").as<Array>()) {
        for (const Value& modifier : *modifiers) {
            const std::string name = modifier.valueOr(std::string{});
            held.shift = held.shift || name == "shift";
            held.control = held.control || name == "control";
            held.alt = held.alt || name == "alt";
            held.super = held.super || name == "super";
        }
    }
    return held;
}

/// The button named `name`: primary (also when empty), secondary or middle.
std::optional<platform::PointerButton> buttonNamed(std::string_view name) {
    if (name.empty() || name == "primary") {
        return platform::PointerButton::Primary;
    }
    if (name == "secondary") {
        return platform::PointerButton::Secondary;
    }
    if (name == "middle") {
        return platform::PointerButton::Middle;
    }
    return std::nullopt;
}

/// The nodes of `node`'s tree whose role is `role` (if not empty) and whose name holds `name` (if
/// not empty), at most `most`.
void collect(const core::AutomationNode& node, std::string_view role, std::string_view name,
             std::size_t most, Array& found) {
    if (found.size() >= most) {
        return;
    }
    const bool roleFits = role.empty() || core::toString(node.info.role) == role;
    const bool nameFits = name.empty() || node.info.name.contains(name);
    if (roleFits && nameFits) {
        found.push_back(toValue(node, 0));
    }
    for (const core::AutomationNode& child : node.children) {
        collect(child, role, name, most, found);
    }
}

/// The first node of `node`'s tree whose role is `role` (if not empty) and whose name holds `name`
/// (if not empty).
std::optional<core::AutomationNode> firstNode(const core::AutomationNode& node,
                                              std::string_view role, std::string_view name) {
    const bool roleFits = role.empty() || core::toString(node.info.role) == role;
    const bool nameFits = name.empty() || node.info.name.contains(name);
    if (roleFits && nameFits) {
        return node;
    }
    for (const core::AutomationNode& child : node.children) {
        if (std::optional<core::AutomationNode> found = firstNode(child, role, name)) {
            return found;
        }
    }
    return std::nullopt;
}

/// `value` as text: a string as it is, a number as JSON writes it, a boolean as true or false.
std::string textOf(const core::AutomationValue& value) {
    if (const auto* string = std::get_if<std::string>(&value)) {
        return *string;
    }
    if (const auto* number = std::get_if<double>(&value)) {
        return json::serialize(Value{*number});
    }
    if (const auto* flag = std::get_if<bool>(&value)) {
        return *flag ? "true" : "false";
    }
    return {};
}

/// The conditions ui_wait_for knows.
constexpr std::array kConditions{"exists",   "gone",      "enabled", "disabled",
                                 "focused",  "selected",  "checked", "unchecked",
                                 "expanded", "collapsed", "visible", "hidden"};

/// Whether `node` (none: it is not there) meets `until`, one of kConditions, and has `value` and
/// a name holding `name` where they are not empty.
bool meets(const std::optional<core::AutomationNode>& node, std::string_view until,
           std::string_view value, std::string_view name) {
    if (until == "gone") {
        return !node.has_value();
    }
    if (!node) {
        return false;
    }
    const core::AutomationState& state = node->info.state;
    const bool fits = (value.empty() || textOf(node->info.value) == value) &&
                      (name.empty() || node->info.name.contains(name));
    const std::array<std::pair<std::string_view, bool>, 11> flags{{{"exists", true},
                                                                   {"enabled", state.enabled},
                                                                   {"disabled", !state.enabled},
                                                                   {"focused", state.focused},
                                                                   {"selected", state.selected},
                                                                   {"checked", state.checked},
                                                                   {"unchecked", !state.checked},
                                                                   {"expanded", state.expanded},
                                                                   {"collapsed", !state.expanded},
                                                                   {"visible", !state.hidden},
                                                                   {"hidden", state.hidden}}};
    const auto* const flag =
        std::ranges::find(flags, until, &std::pair<std::string_view, bool>::first);
    return fits && flag != flags.end() && flag->second;
}

} // namespace

Value toValue(const core::AutomationNode& node, int depth) {
    Map map{{"id", text(node.id.value())},
            {"role", text(core::toString(node.info.role))},
            {"bounds", rect(node.bounds)}};
    if (!node.info.name.empty()) {
        map.insert_or_assign("name", text(node.info.name));
    }
    if (!node.info.description.empty()) {
        map.insert_or_assign("description", text(node.info.description));
    }
    if (Value value = valueOf(node.info.value); !value.isNull()) {
        map.insert_or_assign("value", std::move(value));
    }
    if (Value state = stateOf(node.info.state); !state.as<Array>()->empty()) {
        map.insert_or_assign("state", std::move(state));
    }
    if (!node.info.actions.empty()) {
        Array actions;
        for (const std::string& action : node.info.actions) {
            actions.push_back(text(action));
        }
        map.insert_or_assign("actions", Value{std::move(actions)});
    }
    if (!node.children.empty()) {
        if (depth == 0) {
            map.insert_or_assign("childCount",
                                 whole(static_cast<std::int64_t>(node.children.size())));
        } else {
            Array children;
            for (const core::AutomationNode& child : node.children) {
                children.push_back(toValue(child, depth - 1));
            }
            map.insert_or_assign("children", Value{std::move(children)});
        }
    }
    return Value{std::move(map)};
}

Expected<platform::Key> keyNamed(std::string_view name) {
    for (std::size_t index = 0; index + 1 < kKeyNames.size(); ++index) {
        if (kKeyNames.at(index) == name) {
            return static_cast<platform::Key>(index);
        }
    }
    return foundation::makeUnexpected(ErrorCode::InvalidArgument,
                                      std::format("no key called \"{}\"", name));
}

std::string base64(const std::vector<std::byte>& bytes) {
    constexpr std::string_view kDigits =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    for (std::size_t at = 0; at < bytes.size(); at += 3) {
        const std::size_t left = bytes.size() - at;
        std::uint32_t group = std::to_integer<std::uint32_t>(bytes.at(at)) << 16U;
        if (left > 1) {
            group |= std::to_integer<std::uint32_t>(bytes.at(at + 1)) << 8U;
        }
        if (left > 2) {
            group |= std::to_integer<std::uint32_t>(bytes.at(at + 2));
        }
        out += kDigits.at((group >> 18U) & 0x3FU);
        out += kDigits.at((group >> 12U) & 0x3FU);
        out += left > 1 ? kDigits.at((group >> 6U) & 0x3FU) : '=';
        out += left > 2 ? kDigits.at(group & 0x3FU) : '=';
    }
    return out;
}

McpServer::McpServer(automation::AutomationService& automation, ServerOptions options,
                     core::CommandRouter* commands, core::PropertyStore* properties)
    : m_automation{&automation}
    , m_options{std::move(options)}
    , m_commands{commands}
    , m_properties{properties} {
    addTools();
    addCommandTools();
}

void McpServer::addTools() {
    const Map windowArgument{
        {"window", property("string", "The window's name; the first if left out")}};
    m_tools.push_back({.name = "ui_windows",
                       .description = "The application's windows: their names and sizes in DIPs.",
                       .inputSchema = objectSchema({}),
                       .tier = Tier::Observe,
                       .run = [this](const Value&) -> Expected<Value> {
                           Array windows;
                           for (const automation::WindowEntry& entry : m_automation->windows()) {
                               windows.emplace_back(
                                   Map{{"name", text(entry.name)}, {"bounds", rect(entry.bounds)}});
                           }
                           return Value{Map{{"windows", Value{std::move(windows)}}}};
                       }});
    Map snapshotArguments = windowArgument;
    snapshotArguments.insert_or_assign(
        "depth", property("integer", "How many levels of children to include; all if left out"));
    m_tools.push_back(
        {.name = "ui_snapshot",
         .description =
             "The semantic tree of a window: each widget's id, role, name, value, state, "
             "actions and bounds (DIPs, [x, y, width, height]). Values of sensitive "
             "widgets are never shown. Use the ids with ui_perform.",
         .inputSchema = objectSchema(snapshotArguments),
         .tier = Tier::Observe,
         .run = [this](const Value& arguments) -> Expected<Value> {
             const Expected<core::AutomationNode> tree = m_automation->snapshot(window(arguments));
             if (!tree) {
                 return std::unexpected{tree.error()};
             }
             const auto depth = arguments.at("depth").valueOr(std::int64_t{-1});
             return toValue(*tree, static_cast<int>(depth));
         }});
    Map findArguments = windowArgument;
    findArguments.insert_or_assign("id", property("string", "An exact widget id"));
    findArguments.insert_or_assign("role",
                                   property("string", "A role, such as button or textfield"));
    findArguments.insert_or_assign("name", property("string", "Text that the widget's name holds"));
    m_tools.push_back(
        {.name = "ui_find",
         .description = "Widgets by id, or by role and part of their name (at most 50), without "
                        "their children.",
         .inputSchema = objectSchema(findArguments),
         .tier = Tier::Observe,
         .run = [this](const Value& arguments) -> Expected<Value> {
             if (const auto* id = arguments.at("id").as<std::string>()) {
                 const Expected<core::AutomationNode> node =
                     m_automation->find(*id, window(arguments));
                 if (!node) {
                     return std::unexpected{node.error()};
                 }
                 return Value{Map{{"nodes", Value{Array{toValue(*node, 0)}}}}};
             }
             const Expected<core::AutomationNode> tree = m_automation->snapshot(window(arguments));
             if (!tree) {
                 return std::unexpected{tree.error()};
             }
             constexpr std::size_t kMost = 50;
             Array found;
             collect(*tree, arguments.at("role").valueOr(std::string{}),
                     arguments.at("name").valueOr(std::string{}), kMost, found);
             return Value{Map{{"nodes", Value{std::move(found)}}}};
         }});
    Map waitArguments = findArguments;
    waitArguments.insert_or_assign(
        "until", property("string", "What must hold: exists (default), gone, enabled, disabled, "
                                    "focused, selected, checked, unchecked, expanded, collapsed, "
                                    "visible or hidden"));
    waitArguments.insert_or_assign(
        "value", property("string", "Also: the widget's value, as text, is this"));
    waitArguments.insert_or_assign(
        "name_contains", property("string", "Also: the widget's name holds this (with id)"));
    waitArguments.insert_or_assign(
        "timeout_ms", property("number", "How long to wait at most: 5000 by default, 20000 at "
                                         "most"));
    m_tools.push_back(
        {.name = "ui_wait_for",
         .description = "Waits until a widget (by id, or the first by role and part of its name) "
                        "meets a condition, while the application runs on, e.g. for a dialog to "
                        "open or a result to show after an action. Answers with the widget, or "
                        "fails when the time is up.",
         .inputSchema = objectSchema(waitArguments),
         .tier = Tier::Observe,
         .run = [this](const Value& arguments) { return waitFor(arguments); }});
    if (m_options.encodePng) {
        m_tools.push_back(
            {.name = "ui_screenshot",
             .description = "A PNG of a window as last drawn, at its pixel size. Widgets hidden "
                            "from screenshots, and sensitive ones, show as plain grey boxes.",
             .inputSchema = objectSchema(windowArgument),
             .tier = Tier::Observe,
             .run = [this](const Value& arguments) { return screenshot(arguments); }});
    }
    Map performArguments = windowArgument;
    performArguments.insert_or_assign("id",
                                      property("string", "The widget's id, from ui_snapshot"));
    performArguments.insert_or_assign(
        "action",
        property("string", "click, double_click, right_click, focus, type, key, scroll, hover or "
                           "drag_to"));
    performArguments.insert_or_assign("text", property("string", "For type: the text"));
    performArguments.insert_or_assign(
        "key", property("string", "For key: Enter, Escape, Tab, Space, Backspace, Delete, Left, "
                                  "Right, Up, Down, Home, End, PageUp, PageDown, A-Z, Digit0-9, "
                                  "F1-F12"));
    performArguments.insert_or_assign(
        "modifiers",
        property("array", "Held for key, and while pressing for click, double_click, right_click "
                          "and drag_to (e.g. shift to pan or to add to a selection): any of "
                          "shift, control, alt, super (Command)"));
    performArguments.insert_or_assign("dx", property("number", "For scroll: steps right"));
    performArguments.insert_or_assign("dy",
                                      property("number", "For scroll: steps up (negative: down)"));
    performArguments.insert_or_assign(
        "x", property("number", "Window DIPs. For drag_to: where to. For click, double_click, "
                                "right_click, scroll and hover: where, inside the widget's "
                                "bounds, in place of its middle"));
    performArguments.insert_or_assign("y", property("number", "Window DIPs, as x"));
    performArguments.insert_or_assign(
        "from_x", property("number", "For drag_to: where the drag starts, inside the widget's "
                                     "bounds, in place of its middle (window DIPs)"));
    performArguments.insert_or_assign("from_y", property("number", "As from_x"));
    performArguments.insert_or_assign(
        "button", property("string", "For drag_to: primary (default), secondary or middle"));
    m_tools.push_back({.name = "ui_perform",
                       .description =
                           "Does something to a widget as a user would, through the application's "
                           "own input: its shortcuts and focus rules apply. Take a new snapshot to "
                           "see the result.",
                       .inputSchema = objectSchema(performArguments, {"id", "action"}),
                       .tier = Tier::Interact,
                       .run = [this](const Value& arguments) { return perform(arguments); }});
    {
        m_tools.push_back(
            {.name = "properties_get",
             .description = "The value at a property path, such as commands.<id>.progress.",
             .inputSchema =
                 objectSchema({{"path", property("string", "The property's path")}}, {"path"}),
             .tier = Tier::Observe,
             .run = [this](const Value& arguments) -> Expected<Value> {
                 return Value{
                     Map{{"value", store()->get(arguments.at("path").valueOr(std::string{}))}}};
             },
             .available = [this] { return store() != nullptr; }});
        m_tools.push_back(
            {.name = "properties_set",
             .description = "Sets the value at a property path.",
             .inputSchema =
                 objectSchema({{"path", property("string", "The property's path")},
                               {"value", Value{Map{{"description", text("Any JSON value")}}}}},
                              {"path", "value"}),
             .tier = Tier::Command,
             .run = [this](const Value& arguments) -> Expected<Value> {
                 const std::string path = arguments.at("path").valueOr(std::string{});
                 if (path.empty()) {
                     return foundation::makeUnexpected(ErrorCode::InvalidArgument, "no path");
                 }
                 store()->set(path, arguments.at("value"));
                 return Value{Map{{"set", text(path)}}};
             },
             .available = [this] { return store() != nullptr; }});
    }
}

core::CommandRouter* McpServer::router() const {
    return m_commands != nullptr ? m_commands : m_automation->commands();
}

core::PropertyStore* McpServer::store() const {
    return m_properties != nullptr ? m_properties : m_automation->properties();
}

bool McpServer::isAllowed(std::string_view id) const {
    return m_commands != nullptr ? m_options.commands.contains(id)
                                 : m_automation->allowedCommands().contains(id);
}

void McpServer::addCommandTools() {
    m_tools.push_back(
        {.name = "commands_list",
         .description = "The commands an agent may run, and whether each is running.",
         .inputSchema = objectSchema({}),
         .tier = Tier::Observe,
         .run = [this](const Value&) -> Expected<Value> {
             Array listed;
             for (const std::string& id : router()->commands()) {
                 if (isAllowed(id)) {
                     listed.emplace_back(
                         Map{{"id", text(id)}, {"running", Value{router()->isRunning(id)}}});
                 }
             }
             return Value{Map{{"commands", Value{std::move(listed)}}}};
         },
         .available = [this] { return router() != nullptr; }});
    m_tools.push_back(
        {.name = "command_invoke",
         .description = "Starts a command with arguments. It runs on its own; follow it with "
                        "properties_get commands.<id>.running, .progress and .lastError.",
         .inputSchema =
             objectSchema({{"id", property("string", "The command's id")},
                           {"args", Value{Map{{"description", text("Any JSON value")}}}}},
                          {"id"}),
         .tier = Tier::Command,
         .run = [this](const Value& arguments) -> Expected<Value> {
             const std::string id = arguments.at("id").valueOr(std::string{});
             if (!isAllowed(id)) {
                 return foundation::makeUnexpected(ErrorCode::NotFound,
                                                   std::format("no command \"{}\" for agents", id));
             }
             if (Expected<void> sent = router()->send({.id = id, .args = arguments.at("args")});
                 !sent) {
                 return std::unexpected{sent.error()};
             }
             return Value{Map{{"started", text(id)}}};
         },
         .available = [this] { return router() != nullptr; }});
}

Expected<Value> McpServer::screenshot(const Value& arguments) {
    const Expected<Image> image = m_automation->screenshot(window(arguments));
    if (!image) {
        return std::unexpected{image.error()};
    }
    const Expected<std::vector<std::byte>> png = m_options.encodePng(*image);
    if (!png) {
        return std::unexpected{png.error()};
    }
    return Value{Map{
        {"type", text("image")}, {"mimeType", text("image/png")}, {"data", text(base64(*png))}}};
}

Expected<Value> McpServer::perform(const Value& arguments) {
    const std::string id = arguments.at("id").valueOr(std::string{});
    const std::optional<automation::ActionKind> kind =
        actionNamed(arguments.at("action").valueOr(std::string{}));
    if (!kind) {
        return foundation::makeUnexpected(ErrorCode::InvalidArgument, "unknown action");
    }
    const bool drag = *kind == automation::ActionKind::DragTo;
    const std::optional<platform::PointerButton> button =
        buttonNamed(arguments.at("button").valueOr(std::string{}));
    if (!button) {
        return foundation::makeUnexpected(ErrorCode::InvalidArgument, "unknown button");
    }
    automation::Action action{
        .kind = *kind,
        .text = arguments.at("text").valueOr(std::string{}),
        .modifiers = modifiersIn(arguments),
        .deltaX = number(arguments.at("dx")),
        .deltaY = number(arguments.at("dy")),
        .to = {.x = number(arguments.at("x")), .y = number(arguments.at("y"))},
        .at = drag ? pointAt(arguments, "from_x", "from_y") : pointAt(arguments, "x", "y"),
        .button = *button};
    if (*kind == automation::ActionKind::Key) {
        const Expected<platform::Key> key = keyNamed(arguments.at("key").valueOr(std::string{}));
        if (!key) {
            return std::unexpected{key.error()};
        }
        action.key = *key;
    }
    if (Expected<void> done = m_automation->perform(id, action, window(arguments)); !done) {
        return std::unexpected{done.error()};
    }
    return Value{
        Map{{"done", text(arguments.at("action").valueOr(std::string{}))}, {"id", text(id)}}};
}

std::vector<std::string> McpServer::tools() const {
    std::vector<std::string> names;
    for (const Tool& tool : m_tools) {
        if (offers(tool)) {
            names.push_back(tool.name);
        }
    }
    return names;
}

Value McpServer::callTool(const Value& params) {
    const std::string name = params.at("name").valueOr(std::string{});
    const Value& arguments = params.at("arguments");
    Expected<Value> outcome = foundation::makeUnexpected(
        ErrorCode::NotFound, std::format("no tool \"{}\" at this tier", name));
    const bool waits = name == "ui_wait_for";
    if (waits) {
        const auto since = m_waits.try_emplace(m_message, now()).first->second;
        m_waited = std::chrono::duration_cast<std::chrono::milliseconds>(now() - since);
    }
    for (const Tool& tool : m_tools) {
        if (tool.name == name && offers(tool)) {
            outcome = tool.run(arguments.isNull() ? Value{Map{}} : arguments);
            break;
        }
    }
    if (m_pending) {
        return Value{}; // Not yet: asked again later, and logged once it is over.
    }
    if (waits) {
        m_waits.erase(m_message);
    }
    if (m_options.audit) {
        m_options.audit(std::format(
            "mcp: {} {} -> {}", name, json::serialize(arguments),
            outcome ? std::string{"ok"}
                    : std::format("{}: {}", foundation::toString(outcome.error().code()),
                                  outcome.error().message())));
    }
    return toolResult(outcome);
}

Value McpServer::answer(std::string_view method, const Value& params, bool& failed) {
    failed = false;
    if (method == "initialize") {
        return Value{Map{{"protocolVersion", text(kProtocolVersion)},
                         {"capabilities", Value{Map{{"tools", Value{Map{}}}}}},
                         {"serverInfo", Value{Map{{"name", text(m_options.name)},
                                                  {"version", text(m_options.version)}}}},
                         {"instructions",
                          text("A Coil application. Start with ui_windows and ui_snapshot; act on "
                               "widgets by id with ui_perform; check with ui_snapshot or "
                               "ui_screenshot.")}}};
    }
    if (method == "ping") {
        return Value{Map{}};
    }
    if (method == "tools/list") {
        Array listed;
        for (const Tool& tool : m_tools) {
            if (offers(tool)) {
                listed.emplace_back(Map{{"name", text(tool.name)},
                                        {"description", text(tool.description)},
                                        {"inputSchema", tool.inputSchema}});
            }
        }
        return Value{Map{{"tools", Value{std::move(listed)}}}};
    }
    if (method == "tools/call") {
        if (params.at("name").as<std::string>() == nullptr) {
            failed = true;
            return Value{kInvalidParams};
        }
        return callTool(params);
    }
    failed = true;
    return Value{kMethodNotFound};
}

Expected<Value> McpServer::waitFor(const Value& arguments) {
    const std::string until = arguments.at("until").valueOr(std::string{"exists"});
    if (!std::ranges::contains(kConditions, until)) {
        return foundation::makeUnexpected(ErrorCode::InvalidArgument,
                                          std::format("unknown condition \"{}\"", until));
    }
    constexpr float kDefault = 5'000.0F;
    constexpr float kMost = 20'000.0F;
    const auto timeout = std::chrono::milliseconds{static_cast<std::int64_t>(std::clamp(
        arguments.at("timeout_ms").isNull() ? kDefault : number(arguments.at("timeout_ms")), 0.0F,
        kMost))};
    std::optional<core::AutomationNode> node;
    if (const auto* id = arguments.at("id").as<std::string>()) {
        if (Expected<core::AutomationNode> found = m_automation->find(*id, window(arguments))) {
            node = std::move(*found);
        }
    } else if (const Expected<core::AutomationNode> tree =
                   m_automation->snapshot(window(arguments))) {
        node = firstNode(*tree, arguments.at("role").valueOr(std::string{}),
                         arguments.at("name").valueOr(std::string{}));
    } else {
        return std::unexpected{tree.error()};
    }
    if (meets(node, until, arguments.at("value").valueOr(std::string{}),
              arguments.at("name_contains").valueOr(std::string{}))) {
        Map met{{"met", Value{true}}, {"waited_ms", Value{std::int64_t{m_waited.count()}}}};
        if (node) {
            met.insert_or_assign("node", toValue(*node, 0));
        }
        return Value{std::move(met)};
    }
    if (m_mayWait && m_waited < timeout) {
        m_pending = true;
        return Value{};
    }
    return foundation::makeUnexpected(
        ErrorCode::Unavailable,
        std::format("\"{}\" did not hold within {} ms", until, timeout.count()));
}

bool McpServer::offers(const Tool& tool) const {
    return tool.tier <= m_options.tier && (!tool.available || tool.available());
}

std::chrono::steady_clock::time_point McpServer::now() const {
    return m_options.now ? m_options.now() : std::chrono::steady_clock::now();
}

std::string McpServer::handle(std::string_view message) {
    return answerMessage(message, false).value_or(std::string{});
}

std::optional<std::string> McpServer::respond(std::string_view message) {
    return answerMessage(message, true);
}

std::optional<std::string> McpServer::answerMessage(std::string_view message, bool mayWait) {
    m_message = message;
    m_mayWait = mayWait;
    m_pending = false;
    const Expected<Value> parsed = json::parse(message);
    if (!parsed) {
        return json::serialize(rpcError(Value{}, kParseError, "parse error"));
    }
    const Value& id = parsed->at("id");
    const auto* method = parsed->at("method").as<std::string>();
    if (parsed->as<Map>() == nullptr || method == nullptr) {
        // Answers to the server's own requests, which it does not make, are dropped too.
        return parsed->as<Map>() != nullptr && parsed->at("method").isNull() && !id.isNull()
                   ? std::string{}
                   : json::serialize(rpcError(id, kInvalidRequest, "not a JSON-RPC request"));
    }
    if (id.isNull()) {
        return std::string{}; // A notification, such as notifications/initialized: no answer.
    }
    bool failed = false;
    Value result = answer(*method, parsed->at("params"), failed);
    if (m_pending) {
        return std::nullopt;
    }
    if (failed) {
        const std::int64_t code = result.valueOr(kMethodNotFound);
        return json::serialize(
            rpcError(id, code, code == kInvalidParams ? "invalid params" : "method not found"));
    }
    return json::serialize(
        Value{Map{{"jsonrpc", text("2.0")}, {"id", id}, {"result", std::move(result)}}});
}

} // namespace coil::mcp
