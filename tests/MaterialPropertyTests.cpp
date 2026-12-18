// Material property registry tests (see .codex/MATERIAL_CONTROL_PLAN.md).
#include <eg/engine/MaterialBindingCache.hpp>
#include <eg/engine/MaterialKey.hpp>
#include <eg/engine/MaterialProperties.hpp>
#include <eg/engine/SceneSerializer.hpp>
#include <eg/engine/assets/MaterialSerializer.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <locale>
#include <new>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace {
std::size_t g_allocationCount = 0;
bool g_countAllocations = false;
} // namespace

// Counts heap allocations for the binding-key test.
void* operator new(const std::size_t size)
{
    if (g_countAllocations)
        ++g_allocationCount;
    if (void* pointer = std::malloc(size == 0 ? 1 : size))
        return pointer;
    throw std::bad_alloc();
}

void operator delete(void* pointer) noexcept
{
    std::free(pointer);
}

void operator delete(void* pointer, std::size_t) noexcept
{
    std::free(pointer);
}

namespace {

void Check(const bool condition, const std::string_view message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

constexpr float kFloatMax = (std::numeric_limits<float>::max)();

std::string FloatText(const float value)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(std::numeric_limits<float>::max_digits10) << value;
    return stream.str();
}

std::string DoubleText(const double value)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(std::numeric_limits<double>::max_digits10) << value;
    return stream.str();
}

bool IsIdentifier(const std::string_view text)
{
    if (text.empty())
        return false;
    for (const char c : text) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_';
        if (!ok)
            return false;
    }
    return true;
}

// Sets one property on a material (colors get the same value on every channel).
void SetValue(eg::Material& material, const eg::MaterialPropertyInfo& property,
              const float value)
{
    switch (property.type) {
    case eg::MaterialPropertyType::Number: material.*property.number = value; break;
    case eg::MaterialPropertyType::Color: material.*property.color = {value, value, value}; break;
    case eg::MaterialPropertyType::Choice:
    case eg::MaterialPropertyType::Channel:
        property.intSetter(material, static_cast<int>(value));
        break;
    case eg::MaterialPropertyType::Bool: material.*property.boolean = value != 0.0F; break;
    case eg::MaterialPropertyType::Texture: break;
    }
}

void CheckValue(const eg::Material& material, const eg::MaterialPropertyInfo& property,
                const float expected)
{
    const std::string message = "round trip of " + std::string(property.id);
    switch (property.type) {
    case eg::MaterialPropertyType::Number:
        Check(material.*property.number == expected, message);
        break;
    case eg::MaterialPropertyType::Color: {
        const eg::Vec3 color = material.*property.color;
        Check(color.x == expected && color.y == expected && color.z == expected, message);
        break;
    }
    case eg::MaterialPropertyType::Choice:
    case eg::MaterialPropertyType::Channel:
        Check(static_cast<float>(property.intGetter(material)) == expected, message);
        break;
    case eg::MaterialPropertyType::Bool:
        Check((material.*property.boolean ? 1.0F : 0.0F) == expected, message);
        break;
    case eg::MaterialPropertyType::Texture:
        break;
    }
}

// The registry range must match the serializer's read range: boundary values
// load, values just outside do not.
void TestRangesMatchTheSerializers()
{
    for (const eg::MaterialPropertyInfo& property : eg::MaterialProperties()) {
        if (property.target != eg::MaterialTarget::Material)
            continue;
        if (property.type == eg::MaterialPropertyType::Texture)
            continue;
        // float max formats to a decimal that reads back as a double slightly
        // above float max, which the serializer's double range check rejects;
        // 1e30 exercises the same unbounded range and round trips exactly.
        const float maximum = property.maximum >= kFloatMax ? 1.0e30F : property.maximum;
        for (const float boundary : {property.minimum, maximum}) {
            eg::Material material;
            SetValue(material, property, boundary);
            Check(eg::IsValidMaterial(material),
                  "boundary material is valid: " + std::string(property.id));

            eg::MaterialDocument document;
            document.name = "Range";
            document.material = material;
            std::string text;
            std::string error;
            Check(eg::SerializeMaterial(document, text, &error),
                  "boundary serializes: " + std::string(property.id) + " " + error);
            eg::MaterialDocument loaded;
            Check(eg::DeserializeMaterial(text, loaded, &error),
                  "boundary loads back: " + std::string(property.id) + " " + error);
            CheckValue(loaded.material, property, boundary);

            if (property.type == eg::MaterialPropertyType::Bool)
                continue;
            const bool isMinimum = boundary == property.minimum;
            const bool unboundedMaximum = !isMinimum && property.maximum >= kFloatMax;
            float outside = 0.0F;
            std::string outsideText;
            if (property.type == eg::MaterialPropertyType::Choice ||
                property.type == eg::MaterialPropertyType::Channel) {
                // Choices are whole numbers: step one past the boundary.
                outside = isMinimum ? boundary - 1.0F : boundary + 1.0F;
                outsideText = std::to_string(static_cast<int>(outside));
            } else if (unboundedMaximum) {
                // Above float max there is no finite float: the write would
                // be infinite, and the loader rejects doubles past float max.
                outside = std::numeric_limits<float>::infinity();
                outsideText = DoubleText(1.0e39);
            } else {
                const float step = (std::abs(boundary) + 1.0F) * 1.0e-3F;
                outside = isMinimum ? boundary - step : boundary + step;
                outsideText = DoubleText(static_cast<double>(outside));
            }
            eg::Material invalid;
            SetValue(invalid, property, outside);
            Check(!eg::IsValidMaterial(invalid),
                  "outside the range is invalid: " + std::string(property.id));

            // The same out-of-range value in the document text must be
            // rejected by the loader (its literal range, not only the final
            // validity check).
            const std::string key(property.id);
            std::string oldText;
            std::string newText;
            switch (property.type) {
            case eg::MaterialPropertyType::Number:
                oldText = key + "\": " + FloatText(boundary);
                newText = key + "\": " + outsideText;
                break;
            case eg::MaterialPropertyType::Color: {
                const std::string channel = FloatText(boundary);
                oldText = key + "\": [" + channel + "," + channel + "," + channel + "]";
                // Out-of-range on the first channel; the keys are unique so
                // the array is unambiguous.
                newText = key + "\": [" + outsideText + "," + channel + "," + channel + "]";
                break;
            }
            case eg::MaterialPropertyType::Choice:
            case eg::MaterialPropertyType::Channel:
                oldText = key + "\": " + std::to_string(static_cast<int>(boundary));
                newText = key + "\": " + outsideText;
                break;
            case eg::MaterialPropertyType::Bool:
            case eg::MaterialPropertyType::Texture:
                break;
            }
            oldText = "\"" + oldText;
            newText = "\"" + newText;
            const std::size_t position = text.find(oldText);
            Check(position != std::string::npos,
                  "the document contains the boundary text: " + key);
            std::string crafted = text;
            crafted.replace(position, oldText.size(), newText);
            eg::MaterialDocument rejected;
            Check(!eg::DeserializeMaterial(crafted, rejected, &error),
                  "the loader rejects an out-of-range value: " + key);
        }
    }
}

void TestAccessorsRoundTrip()
{
    for (const eg::MaterialPropertyInfo& property : eg::MaterialProperties()) {
        if (property.target != eg::MaterialTarget::Material)
            continue;
        eg::Material material;
        switch (property.type) {
        case eg::MaterialPropertyType::Number:
        case eg::MaterialPropertyType::Color: {
            const float middle = property.minimum + (property.maximum - property.minimum) * 0.5F;
            SetValue(material, property, middle);
            CheckValue(material, property, middle);
            break;
        }
        case eg::MaterialPropertyType::Choice:
        case eg::MaterialPropertyType::Channel:
            for (int value = static_cast<int>(property.minimum);
                 value <= static_cast<int>(property.maximum); ++value) {
                property.intSetter(material, value);
                Check(property.intGetter(material) == value,
                      "int accessor round trip: " + std::string(property.id));
            }
            break;
        case eg::MaterialPropertyType::Bool:
            material.*property.boolean = true;
            Check(material.*property.boolean, "bool accessor round trip");
            material.*property.boolean = false;
            Check(!(material.*property.boolean), "bool accessor round trip");
            break;
        case eg::MaterialPropertyType::Texture:
            material.*property.texture = "textures/albedo.png";
            Check(material.*property.texture == "textures/albedo.png",
                  "texture accessor round trip: " + std::string(property.id));
            break;
        }
    }
}

void TestInsideRangeStaysValid()
{
    for (const eg::MaterialPropertyInfo& property : eg::MaterialProperties()) {
        if (property.target != eg::MaterialTarget::Material)
            continue;
        for (const float value :
             {property.minimum,
              property.minimum + (property.maximum - property.minimum) * 0.5F,
              property.maximum}) {
            eg::Material material;
            SetValue(material, property, value);
            Check(eg::IsValidMaterial(material),
                  "a value inside the range keeps the material valid: " +
                      std::string(property.id));
        }
    }
}

void TestRegistryShape()
{
    const std::span<const eg::MaterialPropertyInfo> properties = eg::MaterialProperties();
    Check(!properties.empty(), "the registry has entries");
    for (std::size_t i = 0; i < properties.size(); ++i) {
        const eg::MaterialPropertyInfo& property = properties[i];
        Check(!property.id.empty() && !property.label.empty() && !property.category.empty(),
              "ids, labels and categories are set");
        Check(eg::FindMaterialProperty(property.id) == &property,
              "ids resolve to their entry: " + std::string(property.id));
        for (std::size_t j = i + 1; j < properties.size(); ++j)
            Check(properties[i].id != properties[j].id,
                  "ids are unique: " + std::string(property.id));
        switch (property.type) {
        case eg::MaterialPropertyType::Number:
            Check(property.number != nullptr, "numbers have a member accessor");
            break;
        case eg::MaterialPropertyType::Color:
            Check(property.color != nullptr, "colors have a member accessor");
            break;
        case eg::MaterialPropertyType::Choice:
        case eg::MaterialPropertyType::Channel:
            Check(property.intGetter != nullptr && property.intSetter != nullptr,
                  "choices have int accessors");
            break;
        case eg::MaterialPropertyType::Bool:
            Check(property.boolean != nullptr || property.objectBoolean != nullptr,
                  "bools have an accessor");
            break;
        case eg::MaterialPropertyType::Texture:
            Check(property.texture != nullptr, "textures have a member accessor");
            break;
        }
    }
    // Stable ids that plans 1 and 2 already use must stay present.
    for (const std::string_view id : {"opacity", "alphaCutoff", "transmission"})
        Check(eg::FindMaterialProperty(id) != nullptr, "stable material id exists: " + std::string(id));
    const eg::MaterialPropertyInfo* opacity = eg::FindMaterialProperty("opacity");
    Check(opacity != nullptr && opacity->aggregate == eg::MaterialAggregate::Min,
          "opacity aggregates slots by minimum");

    const std::span<const eg::MaterialPropertyExclusion> exclusions =
        eg::ExcludedMaterialProperties();
    Check(exclusions.size() == 3, "three material fields are documented exclusions");
    for (const eg::MaterialPropertyExclusion& exclusion : exclusions) {
        Check(!exclusion.id.empty() && !exclusion.reason.empty(), "exclusions have a reason");
        Check(eg::FindMaterialProperty(exclusion.id) == nullptr,
              "excluded fields are not registered: " + std::string(exclusion.id));
    }
}

void TestObjectProperties()
{
    int count = 0;
    for (const eg::MaterialPropertyInfo& property : eg::MaterialProperties()) {
        if (property.target != eg::MaterialTarget::Object)
            continue;
        ++count;
        Check(property.objectBoolean != nullptr, "object properties have an object accessor");
        Check(property.number == nullptr && property.color == nullptr &&
                  property.boolean == nullptr && property.texture == nullptr &&
                  property.intGetter == nullptr,
              "object properties have no material accessor");
        eg::SceneObject object;
        object.*property.objectBoolean = true;
        Check(object.*property.objectBoolean, "object accessor reads back true");
        object.*property.objectBoolean = false;
        Check(!(object.*property.objectBoolean), "object accessor reads back false");
    }
    Check(count == 2, "castShadow and receiveShadow are the object properties");
    const eg::MaterialPropertyInfo* cast = eg::FindMaterialProperty("castShadow");
    Check(cast != nullptr && cast->target == eg::MaterialTarget::Object &&
              cast->cost == eg::MaterialCost::ShadowKey,
          "castShadow is an object property with the shadow cost class");
}

// Every key the scene serializer writes for a material is either a registry
// id or a documented exclusion, so a future Material field cannot silently
// escape the registry.
void TestSerializerKeysAreRegistered()
{
    eg::Material material;
    for (const eg::MaterialPropertyInfo& property : eg::MaterialProperties()) {
        if (property.target != eg::MaterialTarget::Material)
            continue;
        switch (property.type) {
        case eg::MaterialPropertyType::Texture:
            material.*property.texture = "textures/test.png";
            break;
        default:
            SetValue(material, property, property.minimum);
            break;
        }
    }
    material.sourceFile = "materials/source.egmat";
    material.castShadows = true;
    material.receiveShadows = true;

    eg::Scene scene;
    eg::SceneObject& object = scene.AddObject(eg::ObjectType::Cube);
    object.material = material;

    std::string text;
    std::string error;
    Check(eg::SerializeScene(scene, text, &error), "the scene serializes: " + error);
    const std::size_t start = text.find("{\"baseColor\"");
    Check(start != std::string::npos, "the material object is in the document");
    int depth = 0;
    std::size_t end = std::string::npos;
    for (std::size_t i = start; i < text.size(); ++i) {
        if (text[i] == '{') {
            ++depth;
        } else if (text[i] == '}') {
            --depth;
            if (depth == 0) {
                end = i;
                break;
            }
        }
    }
    Check(end != std::string::npos, "the material object is balanced");
    const std::string_view objectText = std::string_view(text).substr(start, end - start + 1);
    std::vector<std::string> keys;
    for (std::size_t i = 0; i < objectText.size(); ++i) {
        if (objectText[i] != '"')
            continue;
        const std::size_t close = objectText.find('"', i + 1);
        if (close == std::string_view::npos)
            break;
        const std::string_view name = objectText.substr(i + 1, close - i - 1);
        if (close + 1 < objectText.size() && objectText[close + 1] == ':' && IsIdentifier(name))
            keys.emplace_back(name);
        i = close;
    }
    Check(!keys.empty(), "material keys were collected");
    for (const std::string& key : keys) {
        bool known = eg::FindMaterialProperty(key) != nullptr;
        for (const eg::MaterialPropertyExclusion& exclusion : eg::ExcludedMaterialProperties())
            known = known || exclusion.id == key;
        Check(known, "serialized material key is registered or excluded: " + key);
    }
    for (const eg::MaterialPropertyInfo& property : eg::MaterialProperties()) {
        if (property.target != eg::MaterialTarget::Material)
            continue;
        Check(std::find(keys.begin(), keys.end(), std::string(property.id)) != keys.end(),
              "registry property is serialized: " + std::string(property.id));
    }
}

void TestRegistryLookupHelpers()
{
    const std::span<const eg::MaterialPropertyInfo> properties = eg::MaterialProperties();
    for (std::size_t index = 0; index < properties.size(); ++index) {
        const eg::MaterialPropertyInfo& property = properties[index];
        const std::uint16_t field = eg::MaterialPropertyIndex(property.id);
        Check(static_cast<std::size_t>(field) == index + 1,
              "the 1-based field index matches the table order");
        Check(eg::MaterialPropertyAt(field) == &property, "the field index resolves back");
    }
    Check(eg::MaterialPropertyAt(0) == nullptr, "field 0 is none");
    Check(eg::MaterialPropertyAt(static_cast<std::uint16_t>(properties.size() + 1)) == nullptr,
          "a field past the table is none");
    Check(eg::MaterialPropertyIndex("not_a_property") == 0, "unknown ids map to none");
}

void TestChoiceValues()
{
    for (const eg::MaterialPropertyInfo& property : eg::MaterialProperties()) {
        if (!eg::MaterialChoiceProperty(property))
            continue;
        Check(!property.choices.empty(),
              "choices have display names: " + std::string(property.id));
        const int minimum = static_cast<int>(property.minimum);
        const int maximum = static_cast<int>(property.maximum);
        for (int value = minimum; value <= maximum; ++value) {
            const std::uint8_t mode = eg::MaterialChoiceMode(property, value);
            Check(eg::MaterialChoiceValue(property, mode) == value, "the choice mode round trips");
            Check(eg::MaterialChoiceModeValid(property, mode), "every in-range mode is valid");
            const int index = value - minimum;
            Check(index >= 0 && static_cast<std::size_t>(index) < property.choices.size(),
                  "a choice name exists for every value: " + std::string(property.id));
        }
        Check(!eg::MaterialChoiceModeValid(
                  property, eg::MaterialChoiceMode(property, maximum + 1)),
              "a mode past the range is invalid: " + std::string(property.id));
    }
}

void TestTexturePathRules()
{
    Check(eg::IsValidMaterialTexturePath("textures/brick.png"), "a simple path is valid");
    Check(eg::IsValidMaterialTexturePath("a/b/c.JPG"), "extensions are case-insensitive");
    Check(eg::IsValidMaterialTexturePath("brick.jpeg"), "jpeg is valid");
    Check(eg::IsValidMaterialTexturePath("brick.tga"), "tga is valid");
    Check(!eg::IsValidMaterialTexturePath(""), "an empty path is invalid");
    Check(!eg::IsValidMaterialTexturePath("brick.png/"), "a trailing slash is invalid");
    Check(!eg::IsValidMaterialTexturePath("a//b.png"), "an empty segment is invalid");
    Check(!eg::IsValidMaterialTexturePath("./brick.png"), "a dot segment is invalid");
    Check(!eg::IsValidMaterialTexturePath("../brick.png"), "a parent segment is invalid");
    Check(!eg::IsValidMaterialTexturePath("C:/textures/brick.png"),
          "a drive letter is invalid");
    Check(!eg::IsValidMaterialTexturePath("textures\\brick.png"), "backslashes are invalid");
    Check(!eg::IsValidMaterialTexturePath("/brick.png"), "an absolute path is invalid");
    Check(!eg::IsValidMaterialTexturePath("brick.bmp"), "an unknown extension is invalid");
    Check(!eg::IsValidMaterialTexturePath("brick"), "a missing extension is invalid");
    Check(!eg::IsValidMaterialTexturePath(".png"), "a hidden name without a stem is invalid");
    Check(!eg::IsValidMaterialTexturePath(
              std::string(eg::kMaxMaterialTexturePathLength, 'a') + ".png"),
          "a path over the limit is invalid");
}

void TestMaterialBindingKeys()
{
    eg::Material base;
    base.albedoMap = "textures/a.png";
    base.normalMap = "textures/n.png";
    const eg::MaterialBindingKey key = eg::ComputeMaterialBindingKey(base, 0);
    Check(key == eg::ComputeMaterialBindingKey(base, 0), "equal materials give equal keys");

    eg::Material changed = base;
    changed.roughness = 0.9F;
    Check(eg::ComputeMaterialBindingKey(changed, 0) == key,
          "roughness is not in the key without separate maps");
    changed = base;
    changed.occlusionStrength = 0.1F;
    Check(eg::ComputeMaterialBindingKey(changed, 0) == key,
          "occlusion strength is never in the key");
    changed = base;
    changed.albedoMap = "textures/b.png";
    Check(eg::ComputeMaterialBindingKey(changed, 0) != key, "a texture path changes the key");
    changed = base;
    changed.sourceFile = "materials/m.egmat";
    Check(eg::ComputeMaterialBindingKey(changed, 0) != key, "sourceFile changes the key");
    Check(eg::ComputeMaterialBindingKey(base, 1) != key, "the variant index changes the key");

    eg::Material separate = base;
    separate.roughnessMap = "textures/r.png";
    const eg::MaterialBindingKey separateKey = eg::ComputeMaterialBindingKey(separate, 0);
    separate.roughness = 0.9F;
    Check(eg::ComputeMaterialBindingKey(separate, 0) != separateKey,
          "roughness is in the key when separate maps are packed");

    // Distribution: 100k generated materials give 100k distinct keys.
    std::unordered_set<eg::MaterialBindingKey, eg::MaterialBindingKeyHash> keys;
    for (int index = 0; index < 100000; ++index) {
        eg::Material material;
        material.roughness = static_cast<float>(index) * 0.001F;
        material.metallic = static_cast<float>(index % 97) * 0.01F;
        material.albedoMap = "textures/a" + std::to_string(index) + ".png";
        material.emissive = {static_cast<float>(index % 13) * 0.1F, 0.0F, 0.0F};
        keys.insert(eg::ComputeMaterialBindingKey(material, index % 9));
    }
    Check(keys.size() == 100000, "generated keys do not collide");

    g_allocationCount = 0;
    g_countAllocations = true;
    for (int index = 0; index < 1000; ++index) {
        const eg::MaterialBindingKey computed = eg::ComputeMaterialBindingKey(base, index % 9);
        if (computed.high == 0 && computed.low == 0)
            std::cerr << "unexpected zero key\n";
    }
    g_countAllocations = false;
    Check(g_allocationCount == 0, "computing a binding key allocates nothing");
}

void TestBindingLru()
{
    eg::MaterialBindingLru lru(2);
    Check(!lru.Touch({1, 1}).has_value(), "a first use fits");
    Check(!lru.Touch({2, 2}).has_value(), "a second use fits");
    Check(!lru.Touch({1, 1}).has_value(), "a repeated use refreshes");
    const std::optional<eg::MaterialBindingKey> victim = lru.Touch({3, 3});
    Check(victim.has_value() && *victim == eg::MaterialBindingKey{2, 2},
          "the least recently used key is evicted");
    Check(lru.Size() == 2, "the policy stays at its capacity");
    lru.Remove({1, 1});
    Check(lru.Size() == 1, "a removed key leaves the policy");
    lru.Clear();
    Check(lru.Size() == 0, "clear empties the policy");
    eg::MaterialBindingLru zero(0);
    Check(zero.Capacity() == 1, "a zero capacity still keeps one entry");
}

void TestRegistryCategories()
{
    std::vector<std::string_view> categories;
    for (const eg::MaterialPropertyInfo& property : eg::MaterialProperties()) {
        if (std::find(categories.begin(), categories.end(), property.category) ==
            categories.end())
            categories.push_back(property.category);
    }
    Check(categories.size() == 18, "the picker shows one tree per category");
    std::size_t total = 0;
    for (const std::string_view category : categories) {
        std::size_t count = 0;
        for (const eg::MaterialPropertyInfo& property : eg::MaterialProperties())
            count += property.category == category ? 1 : 0;
        Check(count > 0, "every category owns at least one property");
        total += count;
    }
    Check(total == eg::MaterialProperties().size(),
          "grouping the registry visits every property exactly once");
}

void TestValidityHelpers()
{
    Check(eg::IsValidMaterial(eg::Material{}), "the default material is valid");
    eg::Material material;
    material.baseColor.x = 1.5F;
    Check(!eg::IsValidMaterial(material), "an out-of-range base color is invalid");
    material = eg::Material{};
    material.ior = std::numeric_limits<float>::quiet_NaN();
    Check(!eg::IsValidMaterial(material), "a NaN number is invalid");
    material = eg::Material{};
    material.emissive = {10.0F, 0.0F, 5.0F};
    Check(eg::IsValidMaterial(material), "an HDR emissive color is valid");
    material.emissive.y = -1.0F;
    Check(!eg::IsValidMaterial(material), "a negative emissive channel is invalid");
    material = eg::Material{};
    material.aoChannel = 3;
    Check(!eg::IsValidMaterial(material), "an out-of-range channel is invalid");
    Check(eg::IsValidMaterialColor({0.0F, 0.5F, 1.0F}), "a color in range is valid");
    Check(!eg::IsValidMaterialColor({-0.1F, 0.5F, 1.0F}), "a negative color is invalid");
    Check(eg::IsValidMaterialEmissive({0.0F, 100.0F, 0.0F}), "an HDR emissive is valid");
    Check(!eg::IsValidMaterialEmissive({0.0F, -1.0F, 0.0F}), "a negative emissive is invalid");
}

} // namespace

int main()
{
    TestRegistryShape();
    TestRegistryLookupHelpers();
    TestChoiceValues();
    TestTexturePathRules();
    TestMaterialBindingKeys();
    TestBindingLru();
    TestRegistryCategories();
    TestAccessorsRoundTrip();
    TestInsideRangeStaysValid();
    TestValidityHelpers();
    TestObjectProperties();
    TestSerializerKeysAreRegistered();
    TestRangesMatchTheSerializers();
    std::cout << "All material property checks passed\n";
    return 0;
}
