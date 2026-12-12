// «Глубина» — hello-world GDExtension.
//
// Задача T0.6: минимальный класс NeonDepths, который регистрируется в Godot
// 4.7.x через .gdextension и грузится без ошибок. Игровой код сюда не
// добавляется — это проверка сборки и загрузки расширения.

#include <gdextension_interface.h>

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace nd {

namespace {

// Минимальный класс-маркер: GDScript/сцена может создать NeonDepths и
// вызвать ping(). При _ready печатает строку — это видно в логе Godot и
// служит доказательством, что расширение реально загружено.
class NeonDepths : public godot::Node {
    GDCLASS(NeonDepths, godot::Node)

public:
    NeonDepths() = default;
    ~NeonDepths() override = default;

    void _ready() override;
    godot::String ping() const;

protected:
    static void _bind_methods();
};

void NeonDepths::_bind_methods() {
    godot::ClassDB::bind_method(godot::D_METHOD("ping"), &NeonDepths::ping);
}

void NeonDepths::_ready() {
    godot::UtilityFunctions::print("[neon-depths] NeonDepths ready (GDExtension loaded)");
}

godot::String NeonDepths::ping() const {
    return "pong";
}

void initialize_neon_depths_module(godot::ModuleInitializationLevel level) {
    if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        return;
    }
    GDREGISTER_CLASS(NeonDepths);
}

void uninitialize_neon_depths_module(godot::ModuleInitializationLevel level) {
    (void)level;
}

} // namespace

} // namespace nd

extern "C" {

// Точка входа GDExtension. Имя обязано совпадать с entry_symbol в
// godot/neon_depths.gdextension.
GDExtensionBool GDE_EXPORT neon_depths_library_init(
    GDExtensionInterfaceGetProcAddress get_proc_address,
    GDExtensionClassLibraryPtr library,
    GDExtensionInitialization *initialization) {
    godot::GDExtensionBinding::InitObject init_object(get_proc_address, library, initialization);
    init_object.register_initializer(&nd::initialize_neon_depths_module);
    init_object.register_terminator(&nd::uninitialize_neon_depths_module);
    init_object.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
    return init_object.init();
}

} // extern "C"
