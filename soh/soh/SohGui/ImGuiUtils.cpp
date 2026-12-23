#include <algorithm>
#include <set>
#include <vector>
#include <libultraship/libultraship.h>
#include "ImGuiUtils.h"
#include <ship/Context.h>
#include <ship/window/Window.h>
#include "assets/soh_assets.h"
#include "soh/Enhancements/randomizer/rando_hash.h"

std::map<uint32_t, ItemMapEntry> itemMapping = {
    ITEM_MAP_ENTRY(ITEM_STICK),
    ITEM_MAP_ENTRY(ITEM_NUT),
    ITEM_MAP_ENTRY(ITEM_BOMB),
    ITEM_MAP_ENTRY(ITEM_BOW),
    ITEM_MAP_ENTRY(ITEM_ARROW_FIRE),
    ITEM_MAP_ENTRY(ITEM_DINS_FIRE),
    ITEM_MAP_ENTRY(ITEM_SLINGSHOT),
    ITEM_MAP_ENTRY(ITEM_OCARINA_FAIRY),
    ITEM_MAP_ENTRY(ITEM_OCARINA_TIME),
    ITEM_MAP_ENTRY(ITEM_BOMBCHU),
    ITEM_MAP_ENTRY(ITEM_HOOKSHOT),
    ITEM_MAP_ENTRY(ITEM_LONGSHOT),
    ITEM_MAP_ENTRY(ITEM_ARROW_ICE),
    ITEM_MAP_ENTRY(ITEM_FARORES_WIND),
    ITEM_MAP_ENTRY(ITEM_BOOMERANG),
    ITEM_MAP_ENTRY(ITEM_LENS),
    ITEM_MAP_ENTRY(ITEM_BEAN),
    ITEM_MAP_ENTRY(ITEM_HAMMER),
    ITEM_MAP_ENTRY(ITEM_ARROW_LIGHT),
    ITEM_MAP_ENTRY(ITEM_NAYRUS_LOVE),
    ITEM_MAP_ENTRY(ITEM_BOTTLE),
    ITEM_MAP_ENTRY(ITEM_POTION_RED),
    ITEM_MAP_ENTRY(ITEM_POTION_GREEN),
    ITEM_MAP_ENTRY(ITEM_POTION_BLUE),
    ITEM_MAP_ENTRY(ITEM_FAIRY),
    ITEM_MAP_ENTRY(ITEM_FISH),
    ITEM_MAP_ENTRY(ITEM_MILK_BOTTLE),
    ITEM_MAP_ENTRY(ITEM_LETTER_RUTO),
    ITEM_MAP_ENTRY(ITEM_BLUE_FIRE),
    ITEM_MAP_ENTRY(ITEM_BUG),
    ITEM_MAP_ENTRY(ITEM_BIG_POE),
    ITEM_MAP_ENTRY(ITEM_MILK_HALF),
    ITEM_MAP_ENTRY(ITEM_POE),
    ITEM_MAP_ENTRY(ITEM_WEIRD_EGG),
    ITEM_MAP_ENTRY(ITEM_CHICKEN),
    ITEM_MAP_ENTRY(ITEM_LETTER_ZELDA),
    ITEM_MAP_ENTRY(ITEM_MASK_KEATON),
    ITEM_MAP_ENTRY(ITEM_MASK_SKULL),
    ITEM_MAP_ENTRY(ITEM_MASK_SPOOKY),
    ITEM_MAP_ENTRY(ITEM_MASK_BUNNY),
    ITEM_MAP_ENTRY(ITEM_MASK_GORON),
    ITEM_MAP_ENTRY(ITEM_MASK_ZORA),
    ITEM_MAP_ENTRY(ITEM_MASK_GERUDO),
    ITEM_MAP_ENTRY(ITEM_MASK_TRUTH),
    ITEM_MAP_ENTRY(ITEM_SOLD_OUT),
    ITEM_MAP_ENTRY(ITEM_POCKET_EGG),
    ITEM_MAP_ENTRY(ITEM_POCKET_CUCCO),
    ITEM_MAP_ENTRY(ITEM_COJIRO),
    ITEM_MAP_ENTRY(ITEM_ODD_MUSHROOM),
    ITEM_MAP_ENTRY(ITEM_ODD_POTION),
    ITEM_MAP_ENTRY(ITEM_SAW),
    ITEM_MAP_ENTRY(ITEM_SWORD_BROKEN),
    ITEM_MAP_ENTRY(ITEM_PRESCRIPTION),
    ITEM_MAP_ENTRY(ITEM_FROG),
    ITEM_MAP_ENTRY(ITEM_EYEDROPS),
    ITEM_MAP_ENTRY(ITEM_CLAIM_CHECK),
    ITEM_MAP_ENTRY(ITEM_BOW_ARROW_FIRE),
    ITEM_MAP_ENTRY(ITEM_BOW_ARROW_ICE),
    ITEM_MAP_ENTRY(ITEM_BOW_ARROW_LIGHT),
    ITEM_MAP_ENTRY(ITEM_SWORD_KOKIRI),
    ITEM_MAP_ENTRY(ITEM_SWORD_MASTER),
    ITEM_MAP_ENTRY(ITEM_SWORD_BGS),
    ITEM_MAP_ENTRY(ITEM_SHIELD_DEKU),
    ITEM_MAP_ENTRY(ITEM_SHIELD_HYLIAN),
    ITEM_MAP_ENTRY(ITEM_SHIELD_MIRROR),
    ITEM_MAP_ENTRY(ITEM_TUNIC_KOKIRI),
    ITEM_MAP_ENTRY(ITEM_TUNIC_GORON),
    ITEM_MAP_ENTRY(ITEM_TUNIC_ZORA),
    ITEM_MAP_ENTRY(ITEM_BOOTS_KOKIRI),
    ITEM_MAP_ENTRY(ITEM_BOOTS_IRON),
    ITEM_MAP_ENTRY(ITEM_BOOTS_HOVER),
    ITEM_MAP_ENTRY(ITEM_BULLET_BAG_30),
    ITEM_MAP_ENTRY(ITEM_BULLET_BAG_40),
    ITEM_MAP_ENTRY(ITEM_BULLET_BAG_50),
    ITEM_MAP_ENTRY(ITEM_QUIVER_30),
    ITEM_MAP_ENTRY(ITEM_QUIVER_40),
    ITEM_MAP_ENTRY(ITEM_QUIVER_50),
    ITEM_MAP_ENTRY(ITEM_BOMB_BAG_20),
    ITEM_MAP_ENTRY(ITEM_BOMB_BAG_30),
    ITEM_MAP_ENTRY(ITEM_BOMB_BAG_40),
    ITEM_MAP_ENTRY(ITEM_BRACELET),
    ITEM_MAP_ENTRY(ITEM_GAUNTLETS_SILVER),
    ITEM_MAP_ENTRY(ITEM_GAUNTLETS_GOLD),
    ITEM_MAP_ENTRY(ITEM_SCALE_SILVER),
    ITEM_MAP_ENTRY(ITEM_SCALE_GOLDEN),
    ITEM_MAP_ENTRY(ITEM_SWORD_KNIFE),
    ITEM_MAP_ENTRY(ITEM_WALLET_ADULT),
    ITEM_MAP_ENTRY(ITEM_WALLET_GIANT),
    ITEM_MAP_ENTRY(ITEM_SEEDS),
    ITEM_MAP_ENTRY(ITEM_FISHING_POLE),
    ITEM_MAP_ENTRY(ITEM_SONG_MINUET),
    ITEM_MAP_ENTRY(ITEM_SONG_BOLERO),
    ITEM_MAP_ENTRY(ITEM_SONG_SERENADE),
    ITEM_MAP_ENTRY(ITEM_SONG_REQUIEM),
    ITEM_MAP_ENTRY(ITEM_SONG_NOCTURNE),
    ITEM_MAP_ENTRY(ITEM_SONG_PRELUDE),
    ITEM_MAP_ENTRY(ITEM_SONG_LULLABY),
    ITEM_MAP_ENTRY(ITEM_SONG_EPONA),
    ITEM_MAP_ENTRY(ITEM_SONG_SARIA),
    ITEM_MAP_ENTRY(ITEM_SONG_SUN),
    ITEM_MAP_ENTRY(ITEM_SONG_TIME),
    ITEM_MAP_ENTRY(ITEM_SONG_STORMS),
    ITEM_MAP_ENTRY(ITEM_MEDALLION_FOREST),
    ITEM_MAP_ENTRY(ITEM_MEDALLION_FIRE),
    ITEM_MAP_ENTRY(ITEM_MEDALLION_WATER),
    ITEM_MAP_ENTRY(ITEM_MEDALLION_SPIRIT),
    ITEM_MAP_ENTRY(ITEM_MEDALLION_SHADOW),
    ITEM_MAP_ENTRY(ITEM_MEDALLION_LIGHT),
    ITEM_MAP_ENTRY(ITEM_KOKIRI_EMERALD),
    ITEM_MAP_ENTRY(ITEM_GORON_RUBY),
    ITEM_MAP_ENTRY(ITEM_ZORA_SAPPHIRE),
    ITEM_MAP_ENTRY(ITEM_STONE_OF_AGONY),
    ITEM_MAP_ENTRY(ITEM_GERUDO_CARD),
    ITEM_MAP_ENTRY(ITEM_SKULL_TOKEN),
    ITEM_MAP_ENTRY(ITEM_HEART_CONTAINER),
    ITEM_MAP_ENTRY(ITEM_HEART_PIECE),
    ITEM_MAP_ENTRY(ITEM_KEY_BOSS),
    ITEM_MAP_ENTRY(ITEM_COMPASS),
    ITEM_MAP_ENTRY(ITEM_DUNGEON_MAP),
    ITEM_MAP_ENTRY(ITEM_KEY_SMALL),
    ITEM_MAP_ENTRY(ITEM_MAGIC_SMALL),
    ITEM_MAP_ENTRY(ITEM_MAGIC_LARGE),
};

std::map<uint32_t, ItemMapEntry> gregMapping = {
    { ITEM_RUPEE_GREEN, { ITEM_RUPEE_GREEN, "ITEM_RUPEE_GREEN", "ITEM_RUPEE_GREEN_Faded", gRupeeCounterIconTex } }
};

std::map<uint32_t, ItemMapEntry> customItemsMapping = {
    { RG_TRIFORCE_PIECE, { RG_TRIFORCE_PIECE, "RG_TRIFORCE_PIECE", "RG_TRIFORCE_PIECE_Faded", gTriforcePieceTex } },
    { RG_ROCS_FEATHER, { RG_ROCS_FEATHER, "RG_ROCS_FEATHER", "RG_ROCS_FEATHER_Faded", gRocsFeatherTex } },
    { RG_GOHMA_SOUL, { RG_GOHMA_SOUL, "RG_GOHMA_SOUL", "RG_GOHMA_SOUL_Faded", gBossSoulTex } },
    { RG_KING_DODONGO_SOUL,
      { RG_KING_DODONGO_SOUL, "RG_KING_DODONGO_SOUL", "RG_KING_DODONGO_SOUL_Faded", gBossSoulTex } },
    { RG_BARINADE_SOUL, { RG_BARINADE_SOUL, "RG_BARINADE_SOUL", "RG_BARINADE_SOUL_Faded", gBossSoulTex } },
    { RG_PHANTOM_GANON_SOUL,
      { RG_PHANTOM_GANON_SOUL, "RG_PHANTOM_GANON_SOUL", "RG_PHANTOM_GANON_SOUL_Faded", gBossSoulTex } },
    { RG_VOLVAGIA_SOUL, { RG_VOLVAGIA_SOUL, "RG_VOLVAGIA_SOUL", "RG_VOLVAGIA_SOUL_Faded", gBossSoulTex } },
    { RG_MORPHA_SOUL, { RG_MORPHA_SOUL, "RG_MORPHA_SOUL", "RG_MORPHA_SOUL_Faded", gBossSoulTex } },
    { RG_BONGO_BONGO_SOUL, { RG_BONGO_BONGO_SOUL, "RG_BONGO_BONGO_SOUL", "RG_BONGO_BONGO_SOUL_Faded", gBossSoulTex } },
    { RG_TWINROVA_SOUL, { RG_TWINROVA_SOUL, "RG_TWINROVA_SOUL", "RG_TWINROVA_SOUL_Faded", gBossSoulTex } },
    { RG_GANON_SOUL, { RG_GANON_SOUL, "RG_GANON_SOUL", "RG_GANON_SOUL_Faded", gBossSoulTex } },
};

std::map<uint32_t, QuestMapEntry> questMapping = {
    QUEST_MAP_ENTRY(QUEST_MEDALLION_FOREST, dgQuestIconMedallionForestTex),
    QUEST_MAP_ENTRY(QUEST_MEDALLION_FIRE, dgQuestIconMedallionFireTex),
    QUEST_MAP_ENTRY(QUEST_MEDALLION_WATER, dgQuestIconMedallionWaterTex),
    QUEST_MAP_ENTRY(QUEST_MEDALLION_SPIRIT, dgQuestIconMedallionSpiritTex),
    QUEST_MAP_ENTRY(QUEST_MEDALLION_SHADOW, dgQuestIconMedallionShadowTex),
    QUEST_MAP_ENTRY(QUEST_MEDALLION_LIGHT, dgQuestIconMedallionLightTex),
    QUEST_MAP_ENTRY(QUEST_KOKIRI_EMERALD, dgQuestIconKokiriEmeraldTex),
    QUEST_MAP_ENTRY(QUEST_GORON_RUBY, dgQuestIconGoronRubyTex),
    QUEST_MAP_ENTRY(QUEST_ZORA_SAPPHIRE, dgQuestIconZoraSapphireTex),
    QUEST_MAP_ENTRY(QUEST_STONE_OF_AGONY, dgQuestIconStoneOfAgonyTex),
    QUEST_MAP_ENTRY(QUEST_GERUDO_CARD, dgQuestIconGerudosCardTex),
    QUEST_MAP_ENTRY(QUEST_SKULL_TOKEN, dgQuestIconGoldSkulltulaTex),
};

std::map<QuestItem, SongMapEntry> songMapping = {
    SONG_MAP_ENTRY(QUEST_SONG_LULLABY, 224, 107, 255),  SONG_MAP_ENTRY(QUEST_SONG_EPONA, 255, 195, 60),
    SONG_MAP_ENTRY(QUEST_SONG_SARIA, 127, 255, 137),    SONG_MAP_ENTRY(QUEST_SONG_SUN, 255, 255, 60),
    SONG_MAP_ENTRY(QUEST_SONG_TIME, 119, 236, 255),     SONG_MAP_ENTRY(QUEST_SONG_STORMS, 165, 165, 165),
    SONG_MAP_ENTRY(QUEST_SONG_MINUET, 150, 255, 100),   SONG_MAP_ENTRY(QUEST_SONG_BOLERO, 255, 80, 40),
    SONG_MAP_ENTRY(QUEST_SONG_SERENADE, 100, 150, 255), SONG_MAP_ENTRY(QUEST_SONG_REQUIEM, 255, 160, 0),
    SONG_MAP_ENTRY(QUEST_SONG_NOCTURNE, 255, 100, 255), SONG_MAP_ENTRY(QUEST_SONG_PRELUDE, 255, 240, 100),
};

std::array<SongMapEntry, 12> vanillaSongMapping = { {
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_LULLABY, 255, 255, 255),
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_EPONA, 255, 255, 255),
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_SARIA, 255, 255, 255),
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_SUN, 255, 255, 255),
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_TIME, 255, 255, 255),
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_STORMS, 255, 255, 255),
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_MINUET, 150, 255, 100),
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_BOLERO, 255, 80, 40),
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_SERENADE, 100, 150, 255),
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_REQUIEM, 255, 160, 0),
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_NOCTURNE, 255, 100, 255),
    VANILLA_SONG_MAP_ENTRY(QUEST_SONG_PRELUDE, 255, 240, 100),
} };

const char* GetTextureForItemId(uint32_t itemId) {
    auto it = itemMapping.find(itemId);
    if (it != itemMapping.end()) {
        return it->second.name.c_str();
    }
    return nullptr;
}

struct IconSource {
    std::string path;
    ImVec4 tint;
};

static std::map<std::string, IconSource> iconSources;

// Averages an RGBA32 texture down by halves for as long as both sides stay at least minSize. ImGui textures have no
// mipmaps, so drawing a large HD icon at a small size directly would skip most of its pixels and look jagged.
static std::shared_ptr<Fast::Texture> ShrinkIconTexture(const Fast::Texture& source, uint32_t minSize) {
    uint32_t width = source.Width;
    uint32_t height = source.Height;
    std::vector<uint8_t> pixels(source.ImageData, source.ImageData + (size_t)width * height * 4);

    while (width % 2 == 0 && height % 2 == 0 && width / 2 >= minSize && height / 2 >= minSize) {
        const uint32_t newWidth = width / 2;
        const uint32_t newHeight = height / 2;
        std::vector<uint8_t> shrunk((size_t)newWidth * newHeight * 4);

        for (uint32_t y = 0; y < newHeight; y++) {
            for (uint32_t x = 0; x < newWidth; x++) {
                const uint8_t* topLeft = &pixels[((size_t)y * 2 * width + x * 2) * 4];
                const uint8_t* block[] = { topLeft, topLeft + 4, topLeft + (size_t)width * 4,
                                           topLeft + (size_t)width * 4 + 4 };
                uint32_t color[3] = {};
                uint32_t alpha = 0;
                // Weight colors by alpha so that transparent pixels don't darken the edges
                for (const uint8_t* pixel : block) {
                    for (size_t channel = 0; channel < 3; channel++) {
                        color[channel] += pixel[channel] * pixel[3];
                    }
                    alpha += pixel[3];
                }

                uint8_t* out = &shrunk[((size_t)y * newWidth + x) * 4];
                for (size_t channel = 0; channel < 3; channel++) {
                    out[channel] = alpha != 0 ? color[channel] / alpha : 0;
                }
                out[3] = alpha / 4;
            }
        }

        pixels = std::move(shrunk);
        width = newWidth;
        height = newHeight;
    }

    // Init data is required, the resource destructor reads the path from it
    auto texture = std::make_shared<Fast::Texture>(std::make_shared<Ship::ResourceInitData>());
    texture->Type = Fast::TextureType::RGBA32bpp;
    texture->Width = width;
    texture->Height = height;
    texture->ImageDataSize = pixels.size();
    texture->ImageData = new uint8_t[pixels.size()];
    std::copy(pixels.begin(), pixels.end(), texture->ImageData);
    return texture;
}

// Loads the texture pack (alternate asset) version of an icon, leaving `name` unregistered if there isn't a usable one
static void LoadPackIcon(const std::string& name, std::string path, const ImVec4& tint, uint32_t minSize) {
    auto resourceManager = Ship::Context::GetInstance()->GetResourceManager();
    if (resourceManager->OtrSignatureCheck(path.c_str())) {
        path = path.substr(7);
    }
    if (path.empty()) {
        return;
    }

    auto texture = std::dynamic_pointer_cast<Fast::Texture>(
        resourceManager->LoadResource(Ship::IResource::gAltAssetPrefix + path, true));
    if (texture == nullptr || texture->ImageData == nullptr || texture->Width == 0 || texture->Height == 0) {
        return;
    }

    auto gui = Ship::Context::GetInstance()->GetWindow()->GetGui();
    const size_t pixelCount = (size_t)texture->Width * texture->Height;
    const bool isRaw = (texture->Flags & TEX_FLAG_LOAD_AS_RAW) != 0;
    const bool isPalette =
        texture->Type == Fast::TextureType::Palette4bpp || texture->Type == Fast::TextureType::Palette8bpp;

    if ((isRaw && !isPalette) || texture->Type == Fast::TextureType::RGBA32bpp) {
        if (texture->ImageDataSize >= pixelCount * 4) {
            gui->LoadGuiTexture(name, *ShrinkIconTexture(*texture, minSize), tint);
        }
        return;
    }

    size_t bitsPerPixel;
    switch (texture->Type) {
        case Fast::TextureType::RGBA16bpp:
        case Fast::TextureType::GrayscaleAlpha16bpp:
            bitsPerPixel = 16;
            break;
        case Fast::TextureType::Grayscale8bpp:
        case Fast::TextureType::GrayscaleAlpha8bpp:
            bitsPerPixel = 8;
            break;
        case Fast::TextureType::Grayscale4bpp:
        case Fast::TextureType::GrayscaleAlpha4bpp:
            bitsPerPixel = 4;
            break;
        default:
            // Palette textures can't be loaded into ImGui
            return;
    }
    if (texture->ImageDataSize >= (pixelCount * bitsPerPixel + 7) / 8) {
        gui->LoadGuiTexture(name, *texture, tint);
    }
}

void RegisterIconTexture(const std::string& name, const std::string& path, const ImVec4& tint) {
    iconSources[name] = { path, tint };
    Ship::Context::GetInstance()->GetWindow()->GetGui()->LoadGuiTexture(name, path, tint);
}

ImTextureID GetIconTexture(const std::string& name, bool usePackIcons, float drawSize) {
    auto gui = Ship::Context::GetInstance()->GetWindow()->GetGui();

    if (usePackIcons && Ship::Context::GetInstance()->GetResourceManager()->IsAltAssetsEnabled()) {
        auto source = iconSources.find(name);
        if (source != iconSources.end()) {
            // Round the size up to a power of two, so that resizing icons only creates a few versions of each
            uint32_t minSize = 32;
            while (minSize < drawSize && minSize < 256) {
                minSize *= 2;
            }

            // Pack icons are loaded the first time they are drawn and then kept, as the DX11 backend never frees
            // textures. They get their own names so that each window can choose which version to show.
            static std::set<std::string> attemptedIcons;
            const std::string packName = "Pack" + std::to_string(minSize) + "_" + name;
            if (attemptedIcons.insert(packName).second) {
                LoadPackIcon(packName, source->second.path, source->second.tint, minSize);
            }
            if (gui->HasTextureByName(packName)) {
                return gui->GetTextureByName(packName);
            }
        }
    }

    return gui->GetTextureByName(name);
}

void RegisterImGuiItemIcons() {
    for (const auto& entry : itemMapping) {
        RegisterIconTexture(entry.second.name, entry.second.texturePath, ImVec4(1, 1, 1, 1));
        RegisterIconTexture(entry.second.nameFaded, entry.second.texturePath, ImVec4(1, 1, 1, 0.3f));
    }

    for (const auto& entry : gregMapping) {
        ImVec4 gregGreen = ImVec4(42.0f / 255.0f, 169.0f / 255.0f, 40.0f / 255.0f, 1.0f);
        ImVec4 gregFadedGreen = gregGreen;
        gregFadedGreen.w = 0.3f;
        RegisterIconTexture(entry.second.name, entry.second.texturePath, gregGreen);
        RegisterIconTexture(entry.second.nameFaded, entry.second.texturePath, gregFadedGreen);
    }

    for (const auto& entry : customItemsMapping) {
        RegisterIconTexture(entry.second.name, entry.second.texturePath, ImVec4(1, 1, 1, 1));
        RegisterIconTexture(entry.second.nameFaded, entry.second.texturePath, ImVec4(1, 1, 1, 0.3f));
    }

    for (const auto& entry : questMapping) {
        RegisterIconTexture(entry.second.name, entry.second.texturePath, ImVec4(1, 1, 1, 1));
        RegisterIconTexture(entry.second.nameFaded, entry.second.texturePath, ImVec4(1, 1, 1, 0.3f));
    }

    for (const auto& [quest, entry] : songMapping) {
        RegisterIconTexture(entry.name, gSongNoteTex, entry.color);
        ImVec4 fadedCol = entry.color;
        fadedCol.w = 0.3f;
        RegisterIconTexture(entry.nameFaded, gSongNoteTex, fadedCol);
    }

    for (const auto& entry : vanillaSongMapping) {
        RegisterIconTexture(entry.name, gSongNoteTex, entry.color);
        ImVec4 fadedCol = entry.color;
        fadedCol.w = 0.3f;
        RegisterIconTexture(entry.nameFaded, gSongNoteTex, fadedCol);
    }

    for (const auto& entry : gSeedTextures) {
        RegisterIconTexture(entry.tex, entry.tex, ImVec4(1, 1, 1, 1));
    }
}