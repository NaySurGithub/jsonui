#include "jsonui/detail/LabelText.hpp"
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/UiLayout.hpp"
#include "jsonui/detail/layout/BindingOrder.hpp"
#include "jsonui/detail/layout/Dimensions.hpp"
#include "jsonui/detail/layout/Evaluator.hpp"
#include "jsonui/detail/layout/WidgetVisuals.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <optional>
#include <unordered_map>

namespace jsonui::engine::layout {
namespace {
std::string EscapeKey(std::string_view value) {
    if (value.find_first_of("%|:\n") == std::string_view::npos)
        return std::string(value);
    std::string result;
    result.reserve(value.size());
    for (char c : value) {
        switch (c) {
        case '%':
            result += "%25";
            break;
        case '|':
            result += "%7C";
            break;
        case ':':
            result += "%3A";
            break;
        case '\n':
            result += "%0A";
            break;
        default:
            result += c;
            break;
        }
    }
    return result;
}

std::string GeneratedKey(std::string_view scope, std::string_view kind, std::string_view name,
                         std::string_view identity) {
    return std::string(scope) + "|" + std::string(kind) + ":" + EscapeKey(name) + ":" + EscapeKey(identity);
}
}

Collection Evaluator::Row(const std::string& name, int index) const {
    return {name, index, data.CollectionIdentity(name, index)};
}

Evaluator::Evaluator(const UiData& data, const UiServices& services) : data(data), services(services) {
}

bool Evaluator::Global(const std::string& name, json::Value& out) const {
    if (!services.cacheHostReads)
        return data.Global(name, out);
    if (const auto it = globals.find(name); it != globals.end()) {
        if (!it->second)
            return false;
        out = *it->second;
        return true;
    }
    const bool found = data.Global(name, out);
    if (globals.size() < 4096)
        globals.emplace(name, found ? std::optional<json::Value>(out) : std::nullopt);
    return found;
}

int Evaluator::CollectionSize(const std::string& name) const {
    if (!services.cacheHostReads)
        return data.CollectionSize(name);
    if (const auto it = collectionSizes.find(name); it != collectionSizes.end())
        return it->second;
    const int count = data.CollectionSize(name);
    if (collectionSizes.size() < 4096)
        collectionSizes.emplace(name, count);
    return count;
}

std::unique_ptr<LNode> Evaluator::Instantiate(const Node& node,
                                              const std::vector<Collection>& outerCollections,
                                              const Vars* factoryVars, int parentLayer, float inheritedAlpha,
                                              bool parentEnabled, bool parentVisible, const char* runtimeName,
                                              bool artwork, std::string_view generatedScope) {
    if (instantiated >= 100000)
        return nullptr;
    ++instantiated;
    auto n = std::make_unique<LNode>();
    n->src = &node;
    n->type = node.type;
    n->id = runtimeName ? runtimeName : node.name;
    NameScope scope{activeScope, n.get()};
    ScopeGuard guard{activeScope, scope};
    const auto finish = [&]() -> std::unique_ptr<LNode> {
        if (scope.parent) {
            // The owner is implicit in its scope. Only materialize aliases when
            // propagating to the parent; a descendant can shadow the source name.
            if (node.name != n->id && !scope.names.contains(node.name))
                scope.parent->names.insert_or_assign(node.name, n.get());

            // Move non-conflicting entries without allocating or copying names at every depth.
            // Conflicting names still follow the original last-child-wins ordering.
            scope.parent->names.merge(scope.names);
            for (const auto& [name, ptr] : scope.names)
                scope.parent->names.insert_or_assign(name, ptr);
            scope.parent->names.insert_or_assign(n->id, n.get());
            scope.parent->direct.insert_or_assign(n->id, n.get());
        }
        return std::move(n);
    };

    // Only copy the inherited collection chain when this control changes it.
    std::optional<std::vector<Collection>> scoped;
    const auto extend = [&]() -> std::vector<Collection>& {
        if (!scoped)
            scoped.emplace(outerCollections);
        return *scoped;
    };
    if (const json::Value* cn = node.props.Find("collection_name");
        cn && cn->IsString() && !cn->StringOrEmpty().empty() && node.type != "grid") {
        if (outerCollections.empty() || outerCollections.back().name != cn->StringOrEmpty())
            extend().push_back(
                Row(cn->StringOrEmpty(), CollectionSize(cn->StringOrEmpty()) == 1 ? 0 : -1));
    }
    if (const json::Value* ci = node.props.Find("collection_index"); ci && ci->IsNumber()) {
        auto& chain = extend();
        std::string collection;
        if (const auto* cn = node.props.Find("collection_name"); cn && cn->IsString())
            collection = cn->StringOrEmpty();
        if (collection.empty())
            for (const auto& binding : node.bindings) {
                const auto* type = binding.Find("binding_type");
                const auto* name = binding.Find("binding_collection_name");
                if (type &&
                    (type->StringOr("") == "collection_details" ||
                     (chain.empty() && type->StringOrEmpty() == "collection")) &&
                    name && name->IsString()) {
                    collection = name->StringOrEmpty();
                    break;
                }
            }
        const int index = static_cast<int>(std::clamp(ci->NumberOr(), -1.0, 1048576.0));
        auto found = std::find_if(chain.rbegin(), chain.rend(), [&](const Collection& c) {
            return collection.empty() || c.name == collection;
        });
        if (found != chain.rend()) {
            const std::string name = found->name;
            chain.push_back(Row(name, index));
        } else if (!collection.empty()) {
            chain.push_back(Row(collection, index));
        }
    }
    const std::vector<Collection>& collections = scoped ? *scoped : outerCollections;
    if (!collections.empty()) {
        n->collection = collections.back().name;
        n->index = collections.back().index;
    }

    n->instanceKey = node.path.empty() ? node.name : node.path;
    n->instanceKey += generatedScope;
    for (const auto& c : collections) {
        n->instanceKey += "|" + EscapeKey(c.name) + ":" +
                          (c.identity.empty() ? std::to_string(c.index) : "id:" + EscapeKey(c.identity));
        if (c.age > 0)
            n->initialAnimationAge = c.age;
    }
    if (services.controlProperties) {
        if (const auto* state = services.controlProperties(n->instanceKey)) {
            for (const auto& [key, value] : *state)
                n->bag.Set(key, value);
        }
    }
    if (!n->bag.Find("#focused"))
        n->bag.Set("#focused", json::Value(false));
    if (!n->bag.Find("#hovered"))
        n->bag.Set("#hovered", json::Value(false));
    if (!n->bag.Find("#pressed"))
        n->bag.Set("#pressed", json::Value(false));

    for (auto it = collections.rbegin(); it != collections.rend(); ++it) {
        if (it->name != "chat_text_grid")
            continue;
        n->rawChatIndex = it->index;
        break;
    }
    std::optional<Vars> instanceVars;
    if (!node.conditionalVariables.empty()) {
        instanceVars.emplace(factoryVars ? *factoryVars : Vars{});
        for (const auto& condition : node.conditionalVariables) {
            const auto* requiresValue = condition.Find("requires");
            if (requiresValue && !Truthy(ResolveValue(*n, *requiresValue, &*instanceVars)))
                continue;
            for (const auto& [key, value] : condition.ObjectOrEmpty()) {
                if (!key.starts_with('$'))
                    continue;
                const auto split = key.find('|');
                const auto name = key.substr(0, split);
                if (split != std::string::npos && key.substr(split + 1) == "default" &&
                    instanceVars->contains(name))
                    continue;
                instanceVars->insert_or_assign(name, ResolveValue(*n, value, &*instanceVars));
            }
        }
    }
    const Vars* vars = instanceVars ? &*instanceVars : factoryVars;
    bool deferredView = false;
    for (const json::Value& b : node.bindings) {
        if (!b.IsObject() || !b.Find("binding_type") || b.Find("binding_type")->StringOr("") != "view")
            continue;
        const json::Value* sc = b.Find("source_control_name");
        if (sc && sc->IsString() && !sc->StringOrEmpty().empty() &&
            ControlName(sc->StringOrEmpty()) != n->id &&
            !FindControl(ControlName(sc->StringOrEmpty()),
                         b.Find("resolve_sibling_scope") && Truthy(*b.Find("resolve_sibling_scope")),
                         b.Find("resolve_ancestor_scope") && Truthy(*b.Find("resolve_ancestor_scope"))))
            deferredView = true;
    }
    const auto applyOverrides = [&] {
        if (services.controlOverrides) {
            if (const auto* values = services.controlOverrides(n->instanceKey)) {
                for (const auto& [key, value] : *values)
                    n->bag.Set(key, value);
            }
        }
    };
    applyOverrides();
    ApplyBindings(*n, collections, vars, parentVisible);
    applyOverrides();
    MaterializeDefaults(*n, vars);
    ResolveProps(*n, vars);
    if (services.radioSelection && n->type == "toggle" && n->Bool("radio_toggle_group", false)) {
        const auto group = n->Str("toggle_name");
        if (!group.empty()) {
            int& next = radioIndices[group];
            const int forced = static_cast<int>(n->Num("toggle_group_forced_index", -1));
            const int index = forced >= 0 ? forced : next;
            next = std::max(next, index + 1);
            const auto found = services.radioSelection->find(group);
            const int selected = found != services.radioSelection->end()
                                     ? found->second
                                     : static_cast<int>(n->Num("toggle_group_default_selected", 0));
            n->bag.Set("#toggle_state", json::Value(index == selected));
            n->bag.Set("#toggle_index", json::Value(index));
        }
    }
    n->enabled = parentEnabled && n->Bool("enabled", true);

    if (const json::Value* ignored = n->p.Find("ignored"); ignored && Truthy(*ignored))
        return nullptr;

    bool visible = true;
    if (const json::Value* v = n->p.Find("visible"))
        visible = Truthy(*v) || (v->IsString() && v->StringOrEmpty().empty());

    if (const json::Value* v = n->bag.Find("#visible"))
        visible = Truthy(*v);

    if (artwork && !n->bag.Find("#visible")) {
        const auto* declared = node.props.Find("visible");
        if (declared && declared->IsBool() && !declared->BoolOr())
            visible = true;
    }
    n->visible = visible;
    if (services.anim)
        services.anim->liveInstances.insert(n->instanceKey);
    if (services.anim && services.anim->destroyed.contains(n->instanceKey)) {
        services.anim->destroyedSeen.insert(n->instanceKey);
        return nullptr;
    }
    if (visible && parentVisible)
        ApplyAnimations(*n, AnimKey(*n), vars);

    n->layer = parentLayer + static_cast<int>(n->Num("layer", 0));
    float alpha = 1.0f;
    if (const json::Value* a = n->p.Find("alpha")) {
        if (a->IsNumber())
            alpha = static_cast<float>(a->NumberOr());
        else if (a->IsString() && !a->StringOrEmpty().empty() && a->StringOrEmpty()[0] == '@') {
            const auto override = services.alphaOverride
                                      ? services.alphaOverride(a->StringOrEmpty(), n->instanceKey)
                                      : std::nullopt;
            if (override) {
                alpha = *override;
            } else if (visible && parentVisible && services.anim && services.animDef) {
                std::unordered_map<std::string, json::Value> out;
                RunAnimation(a->StringOrEmpty(), n->src->ns, AnimKey(*n) + "|" + a->StringOrEmpty(), n.get(),
                             out, vars);
                const auto it = out.find("alpha");
                alpha = it != out.end() && it->second.IsNumber() ? static_cast<float>(it->second.NumberOr())
                                                                 : 1.0f;
            } else {
                alpha = AnimatedAlpha(a->StringOrEmpty(), n->instanceKey);
            }
        }
    }
    if (const json::Value* a = n->bag.Find("#alpha"); a && a->IsNumber())
        alpha = static_cast<float>(a->NumberOr());
    alpha = std::clamp(alpha, 0.0f, 1.0f);
    n->alpha = inheritedAlpha * alpha;
    const bool propagate = n->Bool("propagate_alpha", false) ||
                           (n->bag.Find("#propagateAlpha") && Truthy(*n->bag.Find("#propagateAlpha")));
    n->descendantAlpha = inheritedAlpha * (propagate ? alpha : 1.0f);

    if (n->type == "label") {
        n->text = ResolveText(*n, vars);
    } else if (n->type == "edit_box") {
        if (const auto* field = n->bag.Find("#property_field"); field && field->IsString())
            n->text = field->StringOrEmpty();
    }

    auto addKid = [&](std::unique_ptr<LNode> kid) {
        if (kid)
            n->kids.push_back(std::move(kid));
    };
    const std::string gridCollection = n->type == "grid" ? n->Str("collection_name") : std::string();
    int cols = 1, rows = 1;
    if (!gridCollection.empty())
        GridDimensions(*n, cols, rows);
    const auto buildGridChild = [&](const Node& child, size_t index) {
        if (gridCollection.empty())
            return Instantiate(child, collections, vars, n->layer, n->descendantAlpha, n->enabled,
                               parentVisible && n->visible, nullptr, IsWidgetArtwork(*n, child.name),
                               generatedScope);
        LNode cell;
        if (const auto* position = child.props.Find("grid_position"))
            cell.p.Set("grid_position", ResolveValue(*n, *position, vars));
        size_t col = 0, row = 0;
        if (!GridCell(*n, cell, index, cols, rows, col, row))
            return std::unique_ptr<LNode>{};
        auto inner = collections;
        const auto slot = n->Str("grid_fill_direction") == "vertical" ? col * static_cast<size_t>(rows) + row
                                                                      : row * static_cast<size_t>(cols) + col;
        inner.push_back(Row(gridCollection, static_cast<int>(slot)));
        return Instantiate(child, inner, vars, n->layer, n->descendantAlpha, n->enabled,
                           parentVisible && n->visible, nullptr, false, generatedScope);
    };
    const auto childCount = node.children.size();
    n->kids.reserve(childCount);
    const auto& order = [&]() -> const std::vector<std::size_t>& {
        if (node.hasBindingPlan || childCount < 2)
            return node.childBindingOrder;
        auto [entry, inserted] = childOrders.try_emplace(&node);
        if (inserted)
            entry->second = ChildBindingOrder(node);
        return entry->second;
    }();
    if (order.empty()) {
        for (std::size_t i = 0; i < childCount; ++i)
            addKid(buildGridChild(*node.children[i], i));
    } else {
        std::vector<std::unique_ptr<LNode>> built(childCount);
        for (const auto index : order)
            built[index] = buildGridChild(*node.children[index], index);
        for (auto& child : built)
            addKid(std::move(child));
    }
    if (deferredView) {
        ApplyBindings(*n, collections, vars, parentVisible);
        applyOverrides();
        MaterializeDefaults(*n, vars);
        ResolveProps(*n, vars, true);
        n->enabled = parentEnabled && n->Bool("enabled", true);

        if (n->type == "label")
            n->text = ResolveText(*n, vars);
        bool nowVisible = true;
        if (const json::Value* v = n->p.Find("visible"))
            nowVisible = Truthy(*v) || (v->IsString() && v->StringOrEmpty().empty());
        if (const json::Value* v = n->bag.Find("#visible"))
            nowVisible = Truthy(*v);
        if (artwork && !n->bag.Find("#visible")) {
            const auto* declared = node.props.Find("visible");
            if (declared && declared->IsBool() && !declared->BoolOr())
                nowVisible = true;
        }
        n->visible = nowVisible;
    }

    if (node.gridTemplate) {
        int cols = 1, rows = 1;
        GridDimensions(*n, cols, rows);
        const std::string collection = n->Str("collection_name");
        int count = std::max(0, cols * rows);
        if (!collection.empty())
            count = std::min(count, CollectionSize(collection));

        if (const std::string rescale = n->Str("grid_rescaling_type");
            rescale == "horizontal" || rescale == "vertical") {
            int maxItems = -1;
            if (const json::Value* m = n->bag.Find("#maximum_grid_items"); m && m->IsNumber())
                maxItems = static_cast<int>(std::clamp(m->NumberOr(0), -1.0, 16384.0));
            else if (const json::Value* m = n->p.Find("maximum_grid_items"); m && m->IsNumber())
                maxItems = static_cast<int>(std::clamp(m->NumberOr(0), -1.0, 16384.0));
            if (collection.empty())
                count = std::max(0, maxItems);
            else
                count = maxItems >= 0 ? std::min(maxItems, CollectionSize(collection))
                                      : CollectionSize(collection);
        }
        count = std::clamp(count, 0, 16384);
        n->kids.reserve(n->kids.size() + static_cast<size_t>(count));
        for (int i = 0; i < count; i++) {
            std::vector<Collection> inner = collections;
            if (!collection.empty())
                inner.push_back(Row(collection, i));
            const auto scope = collection.empty()
                                   ? GeneratedKey(generatedScope, "grid", n->id, std::to_string(i))
                                   : std::string(generatedScope);
            addKid(Instantiate(*node.gridTemplate, inner, vars, n->layer, n->descendantAlpha, n->enabled,
                               parentVisible && n->visible, nullptr, false, scope));
        }
    }
    if (!node.factoryControls.empty()) {
        std::string name = node.name;
        int limit = 16384;
        const json::Value* f = n->p.Find("factory");
        if (f && f->IsObject()) {
            if (const json::Value* fn = f->Find("name"); fn && fn->IsString())
                name = fn->StringOrEmpty();
            if (const auto* max = f->Find("max_children_size"); max && max->IsNumber())
                limit = static_cast<int>(std::clamp(max->NumberOr(), 0.0, 16384.0));
        }
        if (const auto* max = n->p.Find("max_children_size"); max && max->IsNumber())
            limit = std::min(limit, static_cast<int>(std::clamp(max->NumberOr(), 0.0, 16384.0)));
        const auto compile = [&](const FactoryControl& entry) -> std::shared_ptr<Node> {
            if (entry.second)
                return entry.second;
            if (entry.deferred && services.factoryTemplate)
                return services.factoryTemplate(*entry.deferred);
            return {};
        };
        int generated = 0;
        bool expanded = false;
        if (const json::Value* count = n->bag.Find("#collection_length");
            count && count->IsNumber() && node.factoryControls.size() == 1) {
            const std::string c = n->Str("collection_name");
            const int total =
                static_cast<int>(std::clamp(count->NumberOr(), 0.0, static_cast<double>(limit)));
            expanded = true;
            for (int i = 0; i < total; i++) {
                std::vector<Collection> inner = collections;
                if (!inner.empty() && inner.back().name == c && inner.back().index < 0)
                    inner.back() = Row(c, i);
                else if (!c.empty())
                    inner.push_back(Row(c, i));
                auto tmpl = compile(node.factoryControls.front());
                if (!tmpl)
                    break;
                const auto scope = c.empty()
                                       ? GeneratedKey(generatedScope, "factory", name, std::to_string(i))
                                       : std::string(generatedScope);
                auto kid = Instantiate(*tmpl, inner, vars, n->layer, n->descendantAlpha, n->enabled,
                                       parentVisible && n->visible, nullptr, false, scope);
                if (kid) {
                    kid->fromFactory = true;
                    ++generated;
                }
                addKid(std::move(kid));
            }
        }
        if (const json::Value* ids = n->bag.Find("#collection_length"); ids && ids->IsArray()) {
            expanded = true;
            int index = 0;
            for (const json::Value& id : ids->ArrayOrEmpty()) {
                if (generated >= limit)
                    break;
                if (id.IsString())
                    for (const auto& entry : node.factoryControls)
                        if (entry.first == id.StringOrEmpty()) {
                            std::vector<Collection> inner = collections;
                            if (const std::string c = n->Str("collection_name"); !c.empty())
                                inner.push_back(Row(c, index));
                            auto tmpl = compile(entry);
                            if (!tmpl)
                                break;
                            const auto identity = inner.empty() || inner.back().identity.empty()
                                                      ? std::to_string(index)
                                                      : "id:" + inner.back().identity;
                            const auto scope = GeneratedKey(generatedScope, "selector", name,
                                                            id.StringOrEmpty() + ":" + identity);
                            auto kid =
                                Instantiate(*tmpl, inner, vars, n->layer, n->descendantAlpha, n->enabled,
                                            parentVisible && n->visible, nullptr, false, scope);
                            if (kid) {
                                kid->fromFactory = true;
                                ++generated;
                            }
                            addKid(std::move(kid));
                            break;
                        }
                index++;
            }
        }
        if (!expanded) {
            std::unordered_map<std::string, size_t> occurrences;
            size_t ordinal = 0;
            for (const FactoryItem& item : data.Factory(name)) {
                const auto position = ordinal++;
                if (generated >= limit)
                    break;
                for (const auto& entry : node.factoryControls)
                    if (entry.first == item.id) {
                        std::vector<Collection> inner = collections;
                        std::string rowIdentity = item.identity;
                        if (!item.collection.empty()) {
                            auto row = Row(item.collection, item.index);
                            if (!item.identity.empty())
                                row.identity = item.identity;
                            rowIdentity = row.identity;
                            row.age = item.age;
                            inner.push_back(std::move(row));
                        }

                        const auto logical = !rowIdentity.empty() ? "id:" + rowIdentity
                                             : !item.collection.empty()
                                                 ? "row:" + item.collection + ":" + std::to_string(item.index)
                                                 : "ordinal:" + std::to_string(position);
                        auto scope = GeneratedKey(generatedScope, "factory", name, item.id);
                        const auto duplicate = occurrences[scope + "|" + EscapeKey(logical)]++;
                        scope = GeneratedKey(scope, "instance", logical, std::to_string(duplicate));
                        std::optional<Vars> combined;
                        if (!item.vars.empty()) {
                            combined.emplace(vars ? *vars : Vars{});
                            for (const auto& [key, val] : item.vars)
                                combined->insert_or_assign(key, val);
                        }
                        auto tmpl = compile(entry);
                        if (!tmpl)
                            break;
                        auto kid = Instantiate(*tmpl, inner, combined ? &*combined : vars, n->layer, n->descendantAlpha,
                                               n->enabled, parentVisible && n->visible,
                                               name == "chat_item_factory" ? "chat_grid_item" : nullptr,
                                               false, scope);
                        if (kid) {
                            kid->fromFactory = true;
                            ++generated;
                        }
                        addKid(std::move(kid));
                        break;
                    }
            }
        }
    }
    return finish();
}
}

namespace jsonui::engine {
std::unique_ptr<LNode> EvaluateTree(const Node& root, const UiData& data, const UiServices& services,
                                    float guiW, float guiH) {
    layout::Evaluator evaluator(data, services);
    if (AnimHost* host = services.anim) {
        host->epoch++;
        host->liveInstances.clear();
        host->evaluatedAnimationOwners.clear();
        host->animating = false;
        host->observedEvents.clear();
        host->replayNeeded = false;
        const std::string key = root.ns + "." + (root.path.empty() ? root.name : root.path);
        if (host->rootKey != key) {
            const bool switching = !host->rootKey.empty();
            host->rootKey = key;
            if (switching) {
                host->recs.clear();
                host->bindingRecs.clear();
                host->events.clear();
                host->eventSerials.clear();
                host->notifications = {};
            }
            host->Fire("screen.entrance_push");
        }
        host->destroyed.clear();
        host->destroyedSeen.clear();
        for (const auto& rec : host->recs)
            if (rec.second.finished && !rec.second.destroyName.empty())
                host->destroyed.insert(rec.second.destroyName);
    }
    auto tree = evaluator.Instantiate(root, {}, nullptr, 0, 1.0f);
    if (AnimHost* host = services.anim)
        for (auto it = host->recs.begin(); it != host->recs.end();)
            it = (it->second.seen != host->epoch &&
                  (!host->liveInstances.contains(it->second.ownerKey) ||
                   host->evaluatedAnimationOwners.contains(it->second.ownerKey)) &&
                  (it->second.destroyName.empty() || !host->destroyedSeen.contains(it->second.destroyName)))
                     ? host->recs.erase(it)
                     : std::next(it);
    if (AnimHost* host = services.anim)
        std::erase_if(host->bindingRecs, [&](const auto& entry) {
            return !host->liveInstances.contains(entry.second.ownerKey) ||
                   host->epoch - entry.second.seen > 600;
        });
    if (!tree)
        return nullptr;
    if (AnimHost* host = services.anim; host && host->events.contains("screen.exit_pop")) {
        std::unordered_set<std::string> visible;
        const auto visit = [&](const auto& self, const LNode& node) -> void {
            if (!node.visible)
                return;
            visible.insert(node.instanceKey);
            for (const auto& child : node.kids)
                self(self, *child);
        };
        visit(visit, *tree);
        for (auto& [key, rec] : host->recs)
            if (rec.transitionEvent == "screen.exit_pop" && !visible.contains(rec.ownerKey))
                rec.transitionUntil = host->now;
    }
    if (!services.hostWidgetPresentation)
        layout::ApplyWidgetVisuals(*tree);
    evaluator.Measure(*tree, guiW, guiH, layout::kUnknown, layout::kUnknown, layout::kUnknown,
                      layout::kUnknown, true);
    tree->w = guiW;
    tree->h = guiH;
    evaluator.Place(*tree, 0, 0);
    evaluator.FitScrollbars(*tree);
    if (!services.hostWidgetPresentation)
        evaluator.FitSliders(*tree);
    return tree;
}
}
