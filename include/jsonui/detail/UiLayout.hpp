#pragma once
#include "jsonui/animation.hpp"
#include "jsonui/detail/FontKind.hpp"
#include "jsonui/detail/JsonUi.hpp"
#include "jsonui/detail/UiTextureMeta.hpp"
#include "jsonui/value.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace jsonui {
class font_system;
}

namespace jsonui::engine {
struct FactoryItem {
    std::string id;
    Vars vars;
    std::string collection{};
    int index = -1;
    std::string identity{};
    double age = 0;
};

class UiData {
  public:
    virtual ~UiData() = default;
    virtual bool Global(const std::string& name, json::Value& out) const = 0;

    virtual int CollectionSize(const std::string& collection) const {
        return 0;
    }

    virtual std::string CollectionIdentity(const std::string&, int) const {
        return {};
    }

    virtual bool CollectionValue(const std::string& collection, int index, const std::string& binding,
                                 json::Value& out) const {
        return false;
    }

    virtual std::vector<FactoryItem> Factory(const std::string& name) const {
        return {};
    }
};

struct AnimHost {
    struct Rec {
        double start = 0;
        uint64_t seen = 0;
        bool finished = false;
        std::string destroyName, transitionEvent;
        double lastTick = 0, stepElapsed = 0, activation = 0, transitionUntil = 0;
        double stepStart = 0, stepDuration = 0;
        std::string ownerKey;
        size_t step = 0;
        bool started = false;
        uint64_t playSerial = 0, resetSerial = 0, headPlaySerial = 0;
        std::string definitionSignature;
        std::unordered_map<std::string, json::Value> written;
        json::Value stepFrom, stepTo;
    };

    double now = 0;
    uint64_t epoch = 0;
    bool animating = false;
    std::unordered_map<std::string, Rec> recs;

    struct BindingRec {
        json::Value value;
        std::string ownerKey;
        uint64_t seen = 0, updated = 0;
        bool hasValue = false, visible = false, previousVisible = false;
    };

    std::unordered_map<std::string, BindingRec> bindingRecs;
    std::unordered_set<std::string> liveInstances;
    std::unordered_set<std::string> evaluatedAnimationOwners;
    std::unordered_map<std::string, double> events;
    std::unordered_map<std::string, uint64_t> eventSerials;
    uint64_t nextEventSerial = 0;
    std::unordered_set<std::string> observedEvents;
    bool replayNeeded = false;
    animation_notifications notifications;
    std::string rootKey;
    std::unordered_set<std::string> destroyed;
    std::unordered_set<std::string> destroyedSeen;

    double TransitionRemaining(const std::string& event) const {
        const auto serial = eventSerials.find(event);
        if (serial == eventSerials.end())
            return 0;
        if (event == "screen.exit_pop") {
            const auto end = eventSerials.find("screen.exit_end");
            if (end != eventSerials.end() && end->second > serial->second)
                return 0;
        }
        double remaining = 0;
        for (const auto& [key, rec] : recs)
            if (rec.transitionEvent == event && rec.playSerial == serial->second && rec.started &&
                !rec.finished && rec.seen == epoch)
                remaining = std::max(remaining, rec.transitionUntil - now);
        return remaining;
    }

    bool TransitionActive(const std::string& event) const {
        return TransitionRemaining(event) > 0;
    }

    void FireAt(const std::string& name, double time) {
        if (name.empty())
            return;

        const auto existing = events.find(name);
        if (existing != events.end() && existing->second > time)
            return;
        events[name] = time;
        eventSerials[name] = ++nextEventSerial;
        replayNeeded |= observedEvents.contains(name);
        animating = true;
    }

    void Fire(const std::string& name) {
        FireAt(name, now);
    }

    void Notify(animation_event event) {
        if (event.name.empty())
            return;
        FireAt(event.name, event.time);
        constexpr std::size_t maxPending = 4096;
        if (notifications.events.size() < maxPending)
            notifications.events.push_back(std::move(event));
        else
            ++notifications.dropped;
    }
};

struct UiServices {
    bool hostWidgetPresentation = false;
    float scrollOffset = 0;
    const std::unordered_map<std::string, float>* scrollOffsets = nullptr;

    std::function<const Vars*(std::string_view)> controlProperties;

    std::function<const Vars*(std::string_view)> controlOverrides;
    std::function<FontKind(FontKind)> resolveFont;
    std::function<std::optional<float>(std::string_view, std::string_view)> alphaOverride;
    const std::unordered_map<std::string, int>* radioSelection = nullptr;
    std::function<std::shared_ptr<Node>(DeferredFactory&)> factoryTemplate;
    std::function<json::Value(const std::string& ref, const std::string& ns)> animDef;
    AnimHost* anim = nullptr;
    std::function<float(const std::string& text, float scale, FontKind font)> textWidth;
    std::function<float(float scale, FontKind font)> lineHeight;
    std::function<bool(const std::string& texture, int& width, int& height)> textureSize;
    std::function<bool(const std::string& texture, int& width, int& height)> textureBaseSize;
    std::function<std::shared_ptr<const AsepriteAnimation>(const std::string& texture)> textureAnimation;
    std::function<std::string(const std::string& key)> localize;
    // When set, label measurement uses the Bedrock text layout engine (fonts from the pack).
    std::shared_ptr<const font_system> fonts;
    float guiScale = 1;
    // Scroll ranges from the previous layout (for jump_to_bottom_on_update) and offsets the
    // layout itself decided this pass (written back to the widget state).
    const std::unordered_map<std::string, float>* scrollRanges = nullptr;
    std::unordered_map<std::string, float>* scrollWrites = nullptr;
    // Host data is a read-only snapshot for the duration of one evaluation.
    // Opt in when callbacks are pure; never reuse these reads between frames.
    bool cacheHostReads = false;
};

struct LNode {
    const Node* src = nullptr;
    std::string type;
    std::string id;
    bool visible = true, enabled = true;
    bool paint = true;

    bool layoutAnimationPending = false;
    std::string instanceKey;
    double initialAnimationAge = 0;
    json::Value bag = json::Value::MakeObject();

    std::vector<std::string> defaultKeys;
    json::Value p = json::Value::MakeObject();
    float x = 0, y = 0, w = 0, h = 0;
    float ax = 0, ay = 0;

    float scrollTrackTop = 0, scrollTrackHeight = 0, scrollMax = 0;
    float scrollTrackX = 0, scrollTrackWidth = 0;
    float scrollOffset = 0, scrollRange = 0;
    float sliderStart = 0, sliderEnd = 0;
    std::array<float, 4> sliderThumb{};
    bool sliderVertical = false;
    std::optional<float> progressClip;
    bool progressVertical = false;
    int layer = 0;
    float alpha = 1.0f;
    float descendantAlpha = 1.0f;
    std::string collection;
    int index = -1;
    int rawChatIndex = -1;
    std::string text;
    std::vector<std::unique_ptr<LNode>> kids;

    bool measured = false;
    std::array<float, 7> measureInputs{};
    bool dependsW = false, dependsH = false;
    bool fromFactory = false;
    bool needSibW = false, needSibH = false;
    int textLines = 1;
    float textWidth = 0;
    std::vector<std::string> lines;

    std::string Str(const char* key, const std::string& fallback = {}) const {
        const json::Value* v = p.Find(key);
        return v && v->IsString() ? v->StringOrEmpty() : fallback;
    }

    double Num(const char* key, double fallback) const {
        const json::Value* v = p.Find(key);
        return v && v->IsNumber() ? v->NumberOr() : fallback;
    }

    bool Bool(const char* key, bool fallback) const {
        const json::Value* v = p.Find(key);
        if (!v)
            return fallback;
        if (v->IsBool())
            return v->BoolOr();
        if (v->IsNumber())
            return v->NumberOr() != 0;
        return fallback;
    }

    const json::Value* Get(const char* key) const {
        return p.Find(key);
    }
};

std::unique_ptr<LNode> EvaluateTree(const Node& root, const UiData& data, const UiServices& services,
                                    float guiW, float guiH);
}
