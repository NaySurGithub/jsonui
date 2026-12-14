#pragma once

#include <filesystem>
#include <jsonui/detail/UiLayout.hpp>
#include <jsonui/frame.hpp>
#include <jsonui/input.hpp>
#include <memory>

namespace jsonui {
using bindings = engine::Vars;
using services = engine::UiServices;
using font_kind = engine::FontKind;
using factory_item = engine::FactoryItem;
using build_report = engine::BuildReport;
using texture_sidecar = engine::TextureSidecar;

struct collection_row {
    std::string identity;
    bindings properties;
};

class screen;

class binding_writer {
  public:
    explicit binding_writer(screen& s) : target(s) {
    }

    void set(std::string_view name, value v);

    template <fixed_string Name, class T> void set(T&& v) {
        static_assert(Name.view().starts_with("#"));
        set(Name.view(), to_value(std::forward<T>(v)));
    }

  private:
    screen& target;
};
template <class T> struct binder;

class context {
  public:
    context();
    ~context();
    context(context&&) noexcept;
    context& operator=(context&&) noexcept;
    context(const context&) = delete;
    context& operator=(const context&) = delete;

    bool load_packs(std::vector<std::filesystem::path> roots);

    bool load_pack(const std::filesystem::path& root) {
        return load_packs({root});
    }

    bool load_ui_directories(std::vector<std::filesystem::path> roots);
    bool reload();
    bool changed() const;
    const std::vector<std::string>& diagnostics() const;
    std::vector<std::string> definitions();
    value definition_document(std::string_view reference);
    screen create_document(value document, std::string_view reference, bindings variables = {});
    screen create(std::string_view reference, bindings variables = {});
    template <fixed_string Name> screen create(bindings variables = {});

  private:
    struct impl;
    std::unique_ptr<impl> p;
    bool load(std::vector<std::filesystem::path>, bool);
};

class screen {
  public:
    ~screen();
    screen(screen&&) noexcept;
    screen& operator=(screen&&) noexcept;
    screen(const screen&) = delete;
    screen& operator=(const screen&) = delete;
    void set(std::string_view name, value v);

    template <fixed_string Name, class T> void set(T&& v) {
        static_assert(Name.view().starts_with("#"));
        set(Name.view(), to_value(std::forward<T>(v)));
    }

    template <class T>
        requires(!std::same_as<std::remove_cvref_t<T>, value>)
    void set(std::string_view name, T&& v) {
        set(name, to_value(std::forward<T>(v)));
    }

    template <class... A>
        requires(sizeof...(A) > 0 && (std::same_as<std::remove_cvref_t<A>, named_arg> && ...))
    void set(A&&... a) {
        (set(a.name, std::forward<A>(a).data), ...);
    }

    template <class T>
        requires requires(binding_writer& w, const T& v) { binder<T>::bind(w, v); }
    void set(const T& obj) {
        binding_writer writer(*this);
        binder<T>::bind(writer, obj);
    }

    bool unset(std::string_view name);
    void set_variable(std::string_view name, value v);
    bool unset_variable(std::string_view name);
    void set_collection(std::string_view name, std::vector<bindings> rows);
    void set_collection_rows(std::string_view name, std::vector<collection_row> rows);
    void set_factory(std::string_view name, std::vector<factory_item> items);

    void set_services(services svc);
    void fire(std::string_view event);

    animation_notifications take_animation_notifications();

    void apply_input(const std::vector<input_event>& events);
    void set_control_property(std::string_view path, std::string_view property, value v);
    void update(double elapsed_seconds);
    void invalidate();
    const frame& layout(extent viewport);
    const build_report& report() const;
    bool animating() const;
    std::size_t evaluation_count() const;
    std::size_t compilation_count() const;

  private:
    friend class context;
    struct impl;
    explicit screen(std::unique_ptr<impl>);
    std::unique_ptr<impl> p;
};

template <fixed_string Name> screen context::create(bindings vars) {
    static_assert(Name.view().find('.') != std::string_view::npos, "Expected namespace.control");
    return create(Name.view(), std::move(vars));
}

}
