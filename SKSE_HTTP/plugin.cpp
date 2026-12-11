#include <stdio.h>
#include <algorithm>
#include <limits>
#include <mutex>
#include <thread>
#include <Shlobj.h>
#include <cpr\cpr.h>
#include <SKSE_HTTP_TypedDictionary.h>
#include <nlohmann\json.hpp>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/msvc_sink.h>


using json = nlohmann::json;
using namespace SKSE_HTTP_TypedDictionary;


void InitializeLogging() {

    WCHAR userpath[MAX_PATH];
    SHGetFolderPathW(NULL, CSIDL_MYDOCUMENTS, NULL, 0, userpath);

    // Force proper path, otherwise the files end up in 'Skyrim.INI/SKSE'
    std::filesystem::path path(userpath);
    path /= "Skyrim Special Edition/SKSE/SKSE_HTTP.log";


    auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
    std::shared_ptr<spdlog::logger> log = std::make_shared<spdlog::logger>("global log"s, std::move(sink));

    //log = std::make_shared<spdlog::logger>("Global", std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true));
    log->set_level(spdlog::level::trace);
    log->flush_on(spdlog::level::trace);

    spdlog::set_default_logger(std::move(log));
    spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%n] [%l] [%t] [%s:%#] %v");
    //spdlog::set_pattern("[%T.%e] [%=5t] [%L] %v"s);
    }

void toLowerCase(std::string* input) {
    std::transform(input->begin(), input->end(), input->begin(), [](unsigned char c) { return std::tolower(c); });
};

bool test_utf8(std::string input) {
    try {
        json test = {"test", input};
        test.dump();
        return true;
    } catch (...) {
        return false;
    }
};

json getJsonFromHandle(int typedDictionaryHandle)
{
    std::lock_guard<std::recursive_mutex> lock(SKSE_HTTP_TypedDictionary::dictionariesMutex);
    std::shared_ptr<TypedDictionary> dict = SKSE_HTTP_TypedDictionary::dicNestedDictionariesValues[typedDictionaryHandle];
    json jsonToUse;
    if (dict) {
        for (auto& [key, value] : dict->_dicElements) {
            std::string valueType = value->getTypeName();
            if (valueType == "string")
                jsonToUse[key] = dict->getString(key);
            else if (valueType == "int")
                jsonToUse[key] = dict->getInt(key);
            else if (valueType == "float")
                jsonToUse[key] = dict->getFloat(key);
            else if (valueType == "bool")
                jsonToUse[key] = dict->getBool(key);
            else if (valueType == "stringArray")
                jsonToUse[key] = dict->getStringArray(key);
            else if (valueType == "intArray")
                jsonToUse[key] = dict->getIntArray(key);
            else if (valueType == "floatArray")
                jsonToUse[key] = dict->getFloatArray(key);
            else if (valueType == "boolArray")
                jsonToUse[key] = dict->getBoolArray(key);
            else if (valueType == "NestedDictionary") {
                int handle = dict->getNestedDictionary(key);
                jsonToUse[key] = getJsonFromHandle(handle);
            } else if (valueType == "NestedDictionaryArray") {
                std::vector<int> handles = dict->getArrayOfNestedDictionaries(key);
                auto jsonObjects = json::array();
                size_t sizeOfHandles = handles.size();
                for (auto i = 0; i < sizeOfHandles; ++i) {
                    jsonObjects.push_back(getJsonFromHandle(handles[i]));
                }
                jsonToUse[key] = jsonObjects;
            }
        }
    }
    return jsonToUse;
};

int generateDictionaryFromJson(json jsonToUse)
{
    std::lock_guard<std::recursive_mutex> lock(SKSE_HTTP_TypedDictionary::dictionariesMutex);
    int handle = SKSE_HTTP_TypedDictionary::createDictionary();
    for (auto& el : jsonToUse.items())
    {
        std::string key = el.key();
        toLowerCase(&key);
        if (el.value().is_string())
            SKSE_HTTP_TypedDictionary::setString(handle, key, el.value());
        else if (el.value().is_number_integer())
            SKSE_HTTP_TypedDictionary::setInt(handle, key, el.value());
        else if (el.value().is_number_float())
            SKSE_HTTP_TypedDictionary::setFloat(handle, key, el.value());
        else if (el.value().is_boolean())
            SKSE_HTTP_TypedDictionary::setBool(handle, key, el.value());
        else if (el.value().is_object())
        {
            json nested = el.value();
            int subHandle = generateDictionaryFromJson(nested);
            SKSE_HTTP_TypedDictionary::setNestedDictionary(handle, key, subHandle);
        }
        else if (el.value().is_array())
        {
            if(std::all_of(el.value().begin(),el.value().end(), [](const json& elSub){ return elSub.is_string(); }))
                SKSE_HTTP_TypedDictionary::setStringArray(handle, key, el.value());
            else if(std::all_of(el.value().begin(),el.value().end(), [](const json& elSub){ return elSub.is_number_integer(); }))
                SKSE_HTTP_TypedDictionary::setIntArray(handle, key, el.value());
            else if(std::all_of(el.value().begin(),el.value().end(), [](const json& elSub){ return elSub.is_number_float(); }))
                SKSE_HTTP_TypedDictionary::setFloatArray(handle, key, el.value());
            else if(std::all_of(el.value().begin(),el.value().end(), [](const json& elSub){ return elSub.is_boolean(); }))
                SKSE_HTTP_TypedDictionary::setBoolArray(handle, key, el.value());
            else if(std::all_of(el.value().begin(),el.value().end(), [](const json& elSub){ return elSub.is_object(); }))
            {
                std::vector<int> handles;
                for (auto& elSub : el.value().items())
                {
                    json nested = elSub.value();
                    int subHandle = generateDictionaryFromJson(nested);
                    handles.push_back(subHandle);
                }
                SKSE_HTTP_TypedDictionary::setArrayOfNestedDictionaries(handle, key, handles);
            }
        }
                    
    }
    return handle;
};

// Replies are handed to Papyrus one at a time, as they always were. Only their requests run side by side
std::mutex dispatchMutex;

int sendHttpRequestResultToSkyrimEvent(std::string completeReply, RE::BSFixedString papyrusFunctionToCall) {
    try {
        json reply = json::parse(completeReply);
        int newHandle = generateDictionaryFromJson(reply);
        std::lock_guard<std::mutex> lock(dispatchMutex);
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        auto eventArgs = RE::MakeFunctionArguments((int)newHandle);
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
        RE::BSFixedString Skse_Http = "SKSE_HTTP";
        vm->DispatchStaticCall(Skse_Http, papyrusFunctionToCall, eventArgs, callback);
        return 0;
    } catch (...) {
        return 1;
    }
};

void postCallbackMethod(cpr::Response response)
{ 
    if (response.status_code == 200)
    {
        RE::BSFixedString onHttpReplyReceived = "raiseOnHttpReplyReceived";
        sendHttpRequestResultToSkyrimEvent(response.text, onHttpReplyReceived);
    }
    else
    {
        json jsonToUse;
        jsonToUse["SKSE_HTTP_error"] = response.error.message;
        RE::BSFixedString onHttpErrorReceived = "raiseOnHttpErrorReceived";
        sendHttpRequestResultToSkyrimEvent(jsonToUse.dump(), onHttpErrorReceived);
    }
}

void sendLocalhostHttpRequest(RE::StaticFunctionTag*, int typedDictionaryHandle, int port, std::string route, int timeout)
{
    try {
        toLowerCase(&route);
        auto start_jsonfromhandle = std::chrono::steady_clock::now();
        json newJson = getJsonFromHandle(typedDictionaryHandle);
        auto start_send = std::chrono::steady_clock::now();
        std::string textToSend = newJson.dump();
        const std::string address = ":" + std::to_string(port) + "/" + route;
        // Each request on its own thread, so one waiting for a slow reply never holds up the ones sent after it, like the end of
        // the conversation. Not cpr::PostCallback: after the first requests, cpr's thread pool miscounts its idle threads and stops
        // adding any, so every request waited for the one before
        std::thread([address, timeout, textToSend]() {
            try {
                const auto post = [&](const char* host) {
                    return cpr::Post(cpr::Url{"http://" + std::string(host) + address}, cpr::ConnectTimeout{timeout},
                                     cpr::Authentication{"user", "pass", cpr::AuthMode::BASIC},
                                     cpr::Header{{"Content-Type", "application/json"}},
                                     cpr::Header{{"accept", "application/json"}}, cpr::Body{textToSend});
                };
                // 127.0.0.1, not "localhost": Windows gives "localhost" the IPv6 address first, where Mantella doesn't listen, and the
                // connection only went on to 127.0.0.1 after 0.2 s, on every request. "localhost" is still tried, but only if nothing could
                // be reached at 127.0.0.1, so a request that reached Mantella is never sent twice
                cpr::Response response = post("127.0.0.1");
                if (response.error.code == cpr::ErrorCode::COULDNT_CONNECT) {
                    response = post("localhost");
                }
                postCallbackMethod(response);
            } catch (...) {
            }
        }).detach();
    } catch (...) {
    
    }
};

void clearAllDictionaries(RE::StaticFunctionTag*) { clearAll(); };

int createDictionaryRelay(RE::StaticFunctionTag*) { return createDictionary(); };

// Returns the value associated with the @key. If not, returns @default value
std::string getStringRelay(RE::StaticFunctionTag*, int object, std::string key, std::string defaultValue) {
    toLowerCase(&key);
    return getString(object, key, defaultValue);
};
int getIntRelay(RE::StaticFunctionTag*, int object, std::string key, int defaultValue) {
    toLowerCase(&key);
    return getInt(object, key, defaultValue);
};
float getFloatRelay(RE::StaticFunctionTag*, int object, std::string key, float defaultValue) {
    toLowerCase(&key);
    return getFloat(object, key, defaultValue);
};
bool getBoolRelay(RE::StaticFunctionTag*, int object, std::string key, bool defaultValue) {
    toLowerCase(&key);
    return getBool(object, key, defaultValue);
};
int getNestedDictionaryRelay(RE::StaticFunctionTag*, int object, std::string key, int defaultValue) {
    toLowerCase(&key);
    return getNestedDictionary(object, key, defaultValue);
};
std::vector<std::string> getStringArrayRelay(RE::StaticFunctionTag*, int object, std::string key) {
    toLowerCase(&key);
    return getStringArray(object, key);
};
std::vector<int> getIntArrayRelay(RE::StaticFunctionTag*, int object, std::string key) {
    toLowerCase(&key);
    return getIntArray(object, key);
};
std::vector<float> getFloatArrayRelay(RE::StaticFunctionTag*, int object, std::string key) {
    toLowerCase(&key);
    return getFloatArray(object, key);
};
std::vector<bool> getBoolArrayRelay(RE::StaticFunctionTag*, int object, std::string key) {
    toLowerCase(&key);
    return getBoolArray(object, key);
};
std::vector<int> getNestedDictionariesArrayRelay(RE::StaticFunctionTag*, int object, std::string key) {
    toLowerCase(&key);
    return getArrayOfNestedDictionaries(object, key);
};


bool setStringRelay(RE::StaticFunctionTag*, int object, std::string key, std::string value) {
    toLowerCase(&key);
    if (!test_utf8(value)) return false;
    setString(object, key, value);
    return true;
};
void setIntRelay(RE::StaticFunctionTag*, int object, std::string key, int value) {
    toLowerCase(&key);
    setInt(object, key, value);
};
void setFloatRelay(RE::StaticFunctionTag*, int object, std::string key, float value) {
    toLowerCase(&key);
    setFloat(object, key, value);
};
void setBoolRelay(RE::StaticFunctionTag*, int object, std::string key, bool value) {
    toLowerCase(&key);
    setBool(object, key, value);
};
void setNestedDictionaryRelay(RE::StaticFunctionTag*, int object, std::string key, int value) {
    toLowerCase(&key);
    setNestedDictionary(object, key, value);
};
bool setStringArrayRelay(RE::StaticFunctionTag*, int object, std::string key,
                         const std::vector< std::string > value) {
    toLowerCase(&key);
    std::vector<std::string> vector;
    bool result = true;
    try {
        for (int i = 0; i < value.size(); ++i) {
            if (test_utf8(value[i])) {
                vector.push_back(value[i]);
            } else {
                result = false;
            }
        }
    } catch (...) {        
    }
    setStringArray(object, key, vector);
    return true;
};
void setIntArrayRelay(RE::StaticFunctionTag*, int object, std::string key, const std::vector<int> value) {
    toLowerCase(&key);
    std::vector<int> vector;
    try {
        for (int i = 0; i < value.size(); ++i) vector.push_back(value[i]);
    } catch (...) {
    }
    setIntArray(object, key, vector);
};
void setFloatArrayRelay(RE::StaticFunctionTag*, int object, std::string key, const std::vector<float> value) {
    toLowerCase(&key);
    std::vector<float> vector;
    try {
        for (int i = 0; i < value.size(); ++i) vector.push_back(value[i]);
    } catch (...) {
    }
    setFloatArray(object, key, vector);
};
void setBoolArrayRelay(RE::StaticFunctionTag*, int object, std::string key, std::vector<bool> value) {
    toLowerCase(&key);
    std::vector<bool> vector;
    try {
        for (int i = 0; i < value.size(); ++i) vector.push_back(value[i]);
    } catch (...) {
    }
    setBoolArray(object, key, vector);
};
void setNestedDictionariesArrayRelay(RE::StaticFunctionTag*, int object, std::string key,
                                     const std::vector<int> value) {
    toLowerCase(&key);
    std::vector<int> vector;
    try {
        for (int i = 0; i < value.size(); ++i) vector.push_back(value[i]);
    } catch (...) {
    }
    setArrayOfNestedDictionaries(object, key, vector);
};


void TakeScreenShot(RE::StaticFunctionTag* ) {
    INPUT keyEvent[2];
    WORD wkey = 0x2C;               // Prtscreen

    SKSE::log::info("Screenshot");
    keyEvent[0].type = INPUT_KEYBOARD;
    keyEvent[0].ki.wVk = 0;
    keyEvent[0].ki.dwFlags = 0;
    keyEvent[0].ki.time = 0;
    keyEvent[0].ki.dwExtraInfo = GetMessageExtraInfo();
    keyEvent[0].ki.wScan = (WORD)0xb7;
    UINT ret = SendInput(1, keyEvent, sizeof(INPUT));

     Sleep(20);

    keyEvent[0].type = INPUT_KEYBOARD;
    keyEvent[0].ki.wVk = 0;
    keyEvent[0].ki.dwFlags = KEYEVENTF_KEYUP;
    keyEvent[0].ki.time = 0;
    keyEvent[0].ki.dwExtraInfo = GetMessageExtraInfo();
    keyEvent[0].ki.wScan = (WORD)0xb7;
    ret = SendInput(1, keyEvent, sizeof(INPUT));
    }

void RenameScreenshot(RE::StaticFunctionTag*, std::string newname) {
    RE::INISettingCollection* ini = RE::INIPrefSettingCollection::GetSingleton();
    RE::Setting *ssIndex = ini->GetSetting("iScreenShotIndex:Display");
    char exe_path[_MAX_PATH];

    if (ssIndex != nullptr) {
        int SSidx = ssIndex->GetUnsignedInteger() - 1;

        GetModuleFileNameA(NULL, exe_path, _MAX_PATH);			// Skyrim exe
        std::filesystem::path app_path(exe_path);
        std::filesystem::path base_path(app_path.remove_filename());

        std::filesystem::path src_path(base_path / std::format("ScreenShot{:d}.png", SSidx));
        std::filesystem::path dst_path(base_path / newname);
        DeleteFile(dst_path.c_str());

        MoveFile(src_path.c_str(), dst_path.c_str());
        }
    }

RE::BGSVoiceType* GetVoiceType(RE::StaticFunctionTag*, RE::Actor* actor) {
    RE::TESActorBase* actorBase = actor->GetActorBase();
    RE::BGSVoiceType* voiceType = actorBase->voiceType;

    return voiceType;
}

void SetVoiceType(RE::StaticFunctionTag*, RE::Actor* actor, RE::BGSVoiceType* voice) {
    RE::TESActorBase* actorBase = actor->GetActorBase();
    actorBase->voiceType = voice;
}

RE::BGSVoiceType* GetRaceDefaultVoiceType(RE::StaticFunctionTag*, RE::Actor* actor) {
    try {
        if (actor->GetActorBase()->GetSex() == RE::SEX::kMale) {
            RE::BGSVoiceType* voiceType = actor->GetRace()->defaultVoiceTypes[0];
            return voiceType;
        } else {
            RE::BGSVoiceType* voiceType = actor->GetRace()->defaultVoiceTypes[1];
            return voiceType;
        }
    } catch (...) {
        RE::TESActorBase* actorBase = actor->GetActorBase();
        RE::BGSVoiceType* voiceType = actorBase->voiceType;
        return voiceType;
    }
}

void SetRaceDefaultVoiceType(RE::StaticFunctionTag*, RE::Actor* actor, RE::BGSVoiceType* voice) {
    try {
        if (actor->GetActorBase()->GetSex() == RE::SEX::kMale)
            actor->GetRace()->defaultVoiceTypes[0] = voice;
        else
            actor->GetRace()->defaultVoiceTypes[1] = voice;
    } catch (...) {      
    }   
}

//  Returns true, if the container has @key: value pair
bool hasKeyRelay(RE::StaticFunctionTag*, int object, std::string key) { return hasKey(object, key); };

namespace {
    // Whether someone's body is loaded, read from their loaded data rather than through the game's own Get3D: no call into the game
    bool HasBody(const RE::TESObjectREFR* ref) {
        return ref->loadedData && ref->loadedData->data3D;
    }
}

// The living actors within radius game units of center (0 for any distance), in the same interior or worldspace, the player
// left out, each with their distance to center. Taken from the game's lists of actors around the player, so outdoors it also finds
// people in the neighbouring cells, which a cell's own list of references doesn't hold. Only people whose body is loaded: the game's
// lists can hold someone of the same cell whose body isn't loaded, who isn't there to be seen and whose lines end at once without a sound
std::vector<std::pair<RE::Actor*, float>> CollectNearbyActors(RE::TESObjectREFR* center, float radius) {
    std::vector<std::pair<RE::Actor*, float>> result;
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!center || !lists) {
        return result;
    }
    const auto origin = center->GetPosition();
    const auto* centerCell = center->GetParentCell();
    const bool isInterior = centerCell && centerCell->IsInteriorCell();
    const auto* centerWorld = center->GetWorldspace();
    // High: the actors near the player. Middle high: those a little farther in the loaded area, whose AI runs less often
    for (auto* handles : { &lists->highActorHandles, &lists->middleHighActorHandles }) {
        for (auto& handle : *handles) {
            const auto actorPtr = handle.get();
            auto* actor = actorPtr.get();
            if (!actor || actor == center || actor->IsPlayerRef() || actor->IsDead() || !HasBody(actor)) {
                continue;
            }
            // Positions are only comparable within one interior or one worldspace
            const auto* cell = actor->GetParentCell();
            if (!cell) {
                continue;
            }
            if (isInterior ? cell != centerCell : (cell->IsInteriorCell() || actor->GetWorldspace() != centerWorld)) {
                continue;
            }
            const float distance = actor->GetPosition().GetDistance(origin);
            if (radius > 0.0f && distance > radius) {
                continue;
            }
            result.emplace_back(actor, distance);
        }
    }
    return result;
}

// The living actors near center (CollectNearbyActors). Used by Mantella in place of PapyrusUtil's ScanCellNPCs
std::vector<RE::Actor*> GetNearbyActors(RE::StaticFunctionTag*, RE::TESObjectREFR* center, float radius) {
    std::vector<RE::Actor*> result;
    for (const auto& [actor, distance] : CollectNearbyActors(center, radius)) {
        result.push_back(actor);
    }
    return result;
}

// True: this SKSE_HTTP.dll has GetNearbyActors. An older one doesn't know this function, and Papyrus gets false
bool HasNearbyActors(RE::StaticFunctionTag*) { return true; }

namespace {
    enum class Availability { kFree, kBusy, kUnavailable };

    // ActorTypeNPC, the keyword people's races have. Creatures don't have it
    RE::BGSKeyword* PeopleKeyword() {
        static RE::BGSKeyword* keyword = [] {
            auto* found = RE::TESForm::LookupByEditorID<RE::BGSKeyword>("ActorTypeNPC");
            return found ? found : RE::TESForm::LookupByID<RE::BGSKeyword>(0x00013794);
        }();
        return keyword;
    }

    // The NPC the player is talking to in the game's own dialogue
    bool IsInDialogueWithPlayer(RE::Actor* actor) {
        auto* topics = RE::MenuTopicManager::GetSingleton();
        if (!topics) {
            return false;
        }
        const auto speaker = topics->speaker.get();
        return speaker && speaker.get() == actor;
    }

    // Why someone can't talk right now, the numbers GetUnavailableReasons gives Papyrus, which turns them into
    // MantellaActorChecks.UnavailableReason's words
    enum class Reason : std::int32_t {
        kFree = 1, kGone = 2, kPlayer = 3, kDisabled = 4, kDead = 5, kUnconscious = 6, kBleedingOut = 7, kHostile = 8, kInCombat = 9,
        kAsleep = 10, kInScene = 11, kInDialogue = 12
    };

    // Mantella's MantellaActorChecks.UnavailableReason, in the same order, stopping at the first that fails: disabled, dead, unconscious,
    // bleeding out, hostile to the player, in a fight (unless allowInCombat), asleep, in a scene, in the game's dialogue with the player.
    // Whether actor is there at all, or is the player, is the caller's
    Reason WhyUnavailable(RE::Actor* actor, RE::Actor* player, bool allowInCombat) {
        if (actor->IsDisabled()) {
            return Reason::kDisabled;
        }
        if (actor->IsDead()) {
            return Reason::kDead;
        }
        const auto* state = actor->AsActorState();
        if (state && state->IsUnconscious()) {
            return Reason::kUnconscious;
        }
        if (state && state->IsBleedingOut()) {
            return Reason::kBleedingOut;
        }
        if (actor->IsHostileToActor(player)) {
            return Reason::kHostile;
        }
        if (!allowInCombat && actor->IsInCombat()) {
            return Reason::kInCombat;
        }
        if (state && state->GetSitSleepState() == RE::SIT_SLEEP_STATE::kIsSleeping) {
            return Reason::kAsleep;
        }
        if (actor->GetCurrentScene()) {
            return Reason::kInScene;
        }
        if (IsInDialogueWithPlayer(actor)) {
            return Reason::kInDialogue;
        }
        return Reason::kFree;
    }

    // Free to talk; busy when in a scene or in the game's dialogue with the player: they are there and can hear, but can't talk in a
    // Mantella conversation right now; otherwise unavailable (WhyUnavailable)
    Availability CheckAvailability(RE::Actor* actor, RE::Actor* player, bool allowInCombat) {
        switch (WhyUnavailable(actor, player, allowInCombat)) {
            case Reason::kFree:
                return Availability::kFree;
            case Reason::kInScene:
            case Reason::kInDialogue:
                return Availability::kBusy;
            default:
                return Availability::kUnavailable;
        }
    }

    // Mantella's MantellaActorChecks.IsActiveFollower: a vanilla-style follower who is not told to wait, or one recruited with
    // Mantella's follow action (rank 1 in its Following faction)
    bool IsActiveFollower(RE::Actor* actor, RE::TESFaction* following) {
        if (actor->IsPlayerTeammate()) {
            auto* values = actor->AsActorValueOwner();
            if (!values || values->GetActorValue(RE::ActorValue::kWaitingForPlayer) == 0.0f) {
                return true;
            }
        }
        return following && actor->GetFactionRank(following, false) >= 1;
    }

    // Whether actor sees the player or the player sees them. Someone whose body isn't loaded yet can't be seen, and isn't asked: the
    // game's line of sight check works on the body
    bool InSight(RE::Actor* actor, RE::PlayerCharacter* player) {
        if (!HasBody(actor) || !HasBody(player)) {
            return false;
        }
        bool unused = false;
        return actor->HasLineOfSight(player, unused) || player->HasLineOfSight(actor, unused);
    }
}

// Mantella's search for the people near the player who can join a conversation (MantellaShout.FindNearbyAndBusyWith), done here in one
// call. In Papyrus each check on each person waited for the next frame, about 0.3 s a person, so a crowded tavern took seconds.
// People only (ActorTypeNPC), within radius of center, nearest first, at most maxCount (1 to 30). Never someone in exclude (the people
// in the conversation), a follower only with includeFollowers, and with requireLineOfSight only if they see the player or the player
// sees them. With busy false: the people free to talk (CheckAvailability; allowInCombat counts people in a fight as free). With busy
// true: the people who would be found but are busy, in a scene or in the game's dialogue with the player
std::vector<RE::Actor*> FindPeopleNearby(RE::StaticFunctionTag*, RE::TESObjectREFR* center, float radius, bool allowInCombat, bool includeFollowers,
                                         RE::TESFaction* following, bool requireLineOfSight, RE::BGSListForm* exclude, std::int32_t maxCount, bool busy) {
    std::vector<RE::Actor*> result;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!center || !player) {
        return result;
    }
    maxCount = std::clamp(maxCount, 1, 30);
    auto* people = PeopleKeyword();
    auto nearby = CollectNearbyActors(center, radius);
    std::stable_sort(nearby.begin(), nearby.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    const auto wanted = busy ? Availability::kBusy : Availability::kFree;
    for (const auto& [actor, distance] : nearby) {
        if (static_cast<std::int32_t>(result.size()) >= maxCount) {
            break;
        }
        if (people && !actor->HasKeyword(people)) {
            continue;
        }
        if (CheckAvailability(actor, player, allowInCombat) != wanted) {
            continue;
        }
        if (exclude && exclude->HasForm(actor)) {
            continue;
        }
        if (!includeFollowers && IsActiveFollower(actor, following)) {
            continue;
        }
        if (requireLineOfSight && !InSight(actor, player)) {
            continue;
        }
        result.push_back(actor);
    }
    return result;
}

// True: this SKSE_HTTP.dll has FindPeopleNearby. An older one doesn't know this function, and Papyrus gets false
bool HasFindPeopleNearby(RE::StaticFunctionTag*) { return true; }


// ---- People's details in one call each. Every call from Papyrus waits for the next frame (~16 ms), and a loop over people, spells or
// worn items in Papyrus makes one or more calls each. These read the same things, as Mantella's scripts did one by one

namespace {
    const char* FullName(const RE::TESForm* form) {
        const auto* full = form ? form->As<RE::TESFullName>() : nullptr;
        const char* name = full ? full->GetFullName() : nullptr;
        return name ? name : "";
    }

    // Mantella's MantellaEquipmentDescriber.CanBeCast: a spell with a name, whose main effect isn't always on (an ability) and isn't
    // hidden from the player (a spell mods cast by script)
    bool CanBeCast(const RE::SpellItem* spell) {
        if (!spell) {
            return false;
        }
        const std::string_view name = FullName(spell);
        if (name.empty() || name == "MantellaIsTalkingSpell") {
            return false;
        }
        const auto* effect = spell->GetCostliestEffectItem();
        const auto* mainEffect = effect ? effect->baseEffect : nullptr;
        if (!mainEffect) {
            return false;
        }
        if (mainEffect->data.castingType == RE::MagicSystem::CastingType::kConstantEffect) {
            return false;
        }
        return !mainEffect->data.flags.all(RE::EffectSetting::EffectSettingData::Flag::kHideInUI);
    }

    void AddCastableSpell(const RE::SpellItem* spell, std::vector<std::string>& names, std::size_t& count) {
        if (count >= names.size() || !CanBeCast(spell)) {
            return;
        }
        const std::string name = FullName(spell);
        if (std::find(names.begin(), names.begin() + count, name) != names.begin() + count) {
            return;
        }
        names[count++] = name;
    }
}

// The names people are shown with (Papyrus GetDisplayName), in the same order. "" for an empty place
std::vector<std::string> GetDisplayNames(RE::StaticFunctionTag*, std::vector<RE::Actor*> actors) {
    std::vector<std::string> names;
    names.reserve(actors.size());
    for (auto* actor : actors) {
        const char* name = actor ? actor->GetDisplayFullName() : nullptr;
        names.emplace_back(name ? name : "");
    }
    return names;
}

// Their form ids (Papyrus GetFormID), in the same order. 0 for an empty place
std::vector<std::int32_t> GetFormIDs(RE::StaticFunctionTag*, std::vector<RE::Actor*> actors) {
    std::vector<std::int32_t> ids;
    ids.reserve(actors.size());
    for (auto* actor : actors) {
        ids.push_back(actor ? static_cast<std::int32_t>(actor->GetFormID()) : 0);
    }
    return ids;
}

// The spells the NPC can cast, as Mantella's MantellaEquipmentDescriber.GetSpellListFromActor lists them: the spells added to this NPC
// first, then those of base (their Papyrus GetActorBase), up to maxCount, each name once. Always maxCount places, the ones left over
// empty, so Papyrus can tell this from an older SKSE_HTTP.dll, whose missing function gives an empty list
std::vector<std::string> GetCastableSpellNames(RE::StaticFunctionTag*, RE::Actor* actor, RE::TESNPC* base, std::int32_t maxCount) {
    std::vector<std::string> names(static_cast<std::size_t>(std::clamp(maxCount, 1, 128)));
    std::size_t count = 0;
    if (actor) {
        for (const auto* spell : actor->GetActorRuntimeData().addedSpells) {
            AddCastableSpell(spell, names, count);
        }
    }
    const auto* list = base ? base->actorEffects : nullptr;
    if (list && list->spells) {
        for (std::uint32_t i = 0; i < list->numSpells; ++i) {
            AddCastableSpell(list->spells[i], names, count);
        }
    }
    return names;
}

// The names of what the actor wears in each of slots (30 to 61, as Papyrus GetEquippedArmorInSlot), then of the weapon in their right
// hand and in their left hand (GetEquippedWeapon). "" where there is nothing. Always slots + 2 places
std::vector<std::string> GetEquippedNames(RE::StaticFunctionTag*, RE::Actor* actor, std::vector<std::int32_t> slots) {
    std::vector<std::string> names(slots.size() + 2);
    if (!actor) {
        return names;
    }
    auto* changes = actor->GetInventoryChanges(true);
    if (changes && changes->entryList) {
        for (auto* entry : *changes->entryList) {
            if (!entry || !entry->object || !entry->IsWorn()) {
                continue;
            }
            const auto* armor = entry->object->As<RE::TESObjectARMO>();
            if (!armor) {
                continue;
            }
            for (std::size_t i = 0; i < slots.size(); ++i) {
                const auto slot = slots[i];
                if (slot < 30 || slot > 61 || !names[i].empty()) {
                    continue;
                }
                const auto mask = static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(1u << (slot - 30));
                if (armor->HasPartOf(mask)) {
                    names[i] = FullName(armor);
                }
            }
        }
    }
    for (const bool leftHand : { false, true }) {
        const auto* weapon = actor->GetEquippedObject(leftHand);
        if (weapon && weapon->Is(RE::FormType::Weapon)) {
            names[slots.size() + (leftHand ? 1 : 0)] = FullName(weapon);
        }
    }
    return names;
}

// Mantella's IsAGhost, for the voice effect: the game's ghost tags (ActorTypeGhost, Dawnguard's DLC1LD_Ghost) or the ghost glow (AbGhost,
// the College's MGAbGhost). 2 if a ghost, 1 if not. An older SKSE_HTTP.dll without this function gives Papyrus 0
std::int32_t GhostCheck(RE::StaticFunctionTag*, RE::Actor* actor) {
    if (!actor) {
        return 1;
    }
    static auto* ghostTag = RE::TESForm::LookupByID<RE::BGSKeyword>(0x000D205E);
    static auto* dawnguardGhostTag = [] {
        auto* handler = RE::TESDataHandler::GetSingleton();
        return handler ? handler->LookupForm<RE::BGSKeyword>(0x0000A2B4, "Dawnguard.esm") : nullptr;
    }();
    static auto* ghostGlow = RE::TESForm::LookupByID<RE::EffectSetting>(0x0005030E);
    static auto* collegeGhostGlow = RE::TESForm::LookupByID<RE::EffectSetting>(0x0006A156);
    for (const auto* tag : { ghostTag, dawnguardGhostTag }) {
        if (tag && actor->HasKeyword(tag)) {
            return 2;
        }
    }
    auto* target = actor->AsMagicTarget();
    for (auto* glow : { ghostGlow, collegeGhostGlow }) {
        if (glow && target && target->HasMagicEffect(glow)) {
            return 2;
        }
    }
    return 1;
}

// The number Mantella gives people of the same name in a conversation (MantellaConversation.AddActors): how many people in list are
// shown with the same name as actor, actor included. At least 1, so Papyrus can tell this from an older SKSE_HTTP.dll, which gives 0
namespace {
    // Papyrus compares strings without minding upper and lower case ("Whiterun Guard" == "whiterun guard")
    bool SameText(std::string_view a, std::string_view b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
            return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
        });
    }

    std::string_view NameOf(const char* name) { return name ? name : ""; }
}

std::int32_t CountSameName(RE::StaticFunctionTag*, RE::BGSListForm* list, RE::Actor* actor) {
    if (!list || !actor) {
        return 1;
    }
    const char* own = actor->GetDisplayFullName();
    const std::string_view name = own ? own : "";
    std::int32_t count = 0;
    list->ForEachForm([&](RE::TESForm* form) {
        auto* other = form ? form->As<RE::Actor>() : nullptr;
        if (other) {
            if (SameText(name, NameOf(other->GetDisplayFullName()))) {
                ++count;
            }
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return std::max<std::int32_t>(count, 1);
}

// Mantella's MantellaShout.WhyCantJoinWith for the people the Game Master picked, in one call: 1 for each who can join, 2 for each who
// can't. The checks of FindPeopleNearby, measured from the player: free to talk (CheckAvailability), not in exclude (the people in the
// conversation), a follower only with includeFollowers, within radius game units and, with requireLineOfSight, in sight. Papyrus works out
// why only for those who can't. As many as people, so an empty list means an older SKSE_HTTP.dll
std::vector<std::int32_t> CheckCanJoin(RE::StaticFunctionTag*, std::vector<RE::Actor*> people, float radius, bool allowInCombat, bool includeFollowers,
                                       RE::TESFaction* following, bool requireLineOfSight, RE::BGSListForm* exclude) {
    constexpr std::int32_t canJoin = 1;
    constexpr std::int32_t cant = 2;
    std::vector<std::int32_t> result(people.size(), cant);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) {
        return result;
    }
    const auto* playerCell = player->GetParentCell();
    const bool isInterior = playerCell && playerCell->IsInteriorCell();
    const auto* playerWorld = player->GetWorldspace();
    for (std::size_t i = 0; i < people.size(); ++i) {
        auto* actor = people[i];
        if (!actor || actor->IsPlayerRef()) {
            continue;
        }
        if (CheckAvailability(actor, player, allowInCombat) != Availability::kFree) {
            continue;
        }
        if (exclude && exclude->HasForm(actor)) {
            continue;
        }
        if (!includeFollowers && IsActiveFollower(actor, following)) {
            continue;
        }
        // Positions are only comparable within one interior or one worldspace
        const auto* cell = actor->GetParentCell();
        if (!cell || (isInterior ? cell != playerCell : (cell->IsInteriorCell() || actor->GetWorldspace() != playerWorld))) {
            continue;
        }
        if (actor->GetPosition().GetDistance(player->GetPosition()) > radius) {
            continue;
        }
        if (requireLineOfSight && !InSight(actor, player)) {
            continue;
        }
        result[i] = canJoin;
    }
    return result;
}

// Mantella's MantellaActorChecks.UnavailableReason for each of people, in one call: in Papyrus its checks took a frame each, about 10
// frames a person. In the same order, a number for each (Reason): 1 free to talk, 2 gone (an empty place), 3 the player, 4 disabled,
// 5 dead, 6 unconscious, 7 bleeding out, 8 hostile to the player, 9 in a fight (only without allowInCombat), 10 asleep, 11 in a scene,
// 12 in the game's dialogue with the player. As many as people, so an empty list means an older SKSE_HTTP.dll
std::vector<std::int32_t> GetUnavailableReasons(RE::StaticFunctionTag*, std::vector<RE::Actor*> people, bool allowInCombat) {
    std::vector<std::int32_t> result;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) {
        return result;
    }
    result.reserve(people.size());
    for (auto* actor : people) {
        Reason reason = Reason::kGone;
        if (actor && actor->IsPlayerRef()) {
            reason = Reason::kPlayer;
        } else if (actor) {
            reason = WhyUnavailable(actor, player, allowInCombat);
        }
        result.push_back(static_cast<std::int32_t>(reason));
    }
    return result;
}

// Papyrus's GetDistance from `from` to each of people, in game units, in the same order, in one call: each was a frame in Papyrus.
// The largest float for an empty place, and for someone in another interior or worldspace, whose position can't be compared, so they
// sort last. As many as people, so an empty list means an older SKSE_HTTP.dll (or no `from`)
std::vector<float> GetDistancesTo(RE::StaticFunctionTag*, RE::TESObjectREFR* from, std::vector<RE::Actor*> people) {
    std::vector<float> result;
    if (!from) {
        return result;
    }
    const auto origin = from->GetPosition();
    const auto* fromCell = from->GetParentCell();
    const bool isInterior = fromCell && fromCell->IsInteriorCell();
    const auto* fromWorld = from->GetWorldspace();
    result.reserve(people.size());
    for (auto* actor : people) {
        float distance = (std::numeric_limits<float>::max)(); // In brackets: windows.h may define a max macro
        const auto* cell = actor ? actor->GetParentCell() : nullptr;
        if (cell && (isInterior ? cell == fromCell : (!cell->IsInteriorCell() && actor->GetWorldspace() == fromWorld))) {
            distance = actor->GetPosition().GetDistance(origin);
        }
        result.push_back(distance);
    }
    return result;
}

// A form as Papyrus turns it into text: "[Race <NordRace (00013746)>]", with the editor ID the game keeps for races and voice types,
// and "None" for none
std::string PapyrusFormText(std::string_view typeName, const RE::TESForm* form) {
    if (!form) {
        return "None";
    }
    const char* editorID = form->GetFormEditorID();
    return std::format("[{} <{} ({:08X})>]", typeName, editorID ? editorID : "", form->GetFormID());
}

// Mantella's MantellaConversation.buildActorSetting and buildNearbySetting, the values that are plain reads, in one call: each was a call
// from Papyrus that waited for the next frame, about 0.2 s a person in all. Written straight into the dictionary handle, under the keys
// Papyrus gives, in this order (an empty key is left out): base ID, reference ID, name (with the same-name number), is the player, sex,
// is a ghost, one of a kind, has a name of their own, the name of the people built like them, the plugin and local ID of their base (for
// MantellaVoiceClips), in combat. base and builtFrom are Papyrus's GetActorBase and GetLeveledActorBase, which decide whose bio is found.
// For the player, one of a kind, own name and the plugin are left out, as in Papyrus. With 16 keys, also the race, the relationship rank
// with the player, the voice type and whether they fight the player, each another frame in Papyrus: the race and the voice type as Papyrus
// writes a form as text ("[Race <NordRace (00013746)>]"). 2 when those were written too, 1 when only the first 12 were; 0, as from an older
// SKSE_HTTP.dll, when nothing was written, and Papyrus asks for each value itself. An older SKSE_HTTP.dll takes only 12 keys
std::int32_t FillActorBasics(RE::StaticFunctionTag*, std::int32_t handle, std::vector<std::string> keys, RE::Actor* actor, RE::TESNPC* base,
                             RE::TESNPC* builtFrom, RE::TESFaction* participants) {
    enum Key { kBaseID, kRefID, kName, kIsPlayer, kGender, kIsGhost, kIsUnique, kHasOwnName, kCrowdName, kPlugin, kLocalID, kInCombat, kCount,
               kRace = kCount, kRelationshipRank, kVoiceType, kIsEnemy, kCountWithExtras };
    if (!actor || !handle || (keys.size() != kCount && keys.size() != kCountWithExtras)) {
        return 0;
    }
    for (auto& key : keys) {
        toLowerCase(&key); // As setInt, setString and setBool from Papyrus store them
    }
    // As setString from Papyrus: a string that isn't valid UTF-8 isn't stored
    const auto putString = [&](const std::string& key, std::string value) {
        if (test_utf8(value)) {
            setString(handle, key, value);
        }
    };
    // Each write locks the dictionaries itself, and skips a handle that doesn't exist, as from Papyrus
    const auto has = [&](Key key) { return !keys[key].empty(); };
    const bool isPlayer = actor->IsPlayerRef();
    if (has(kBaseID)) {
        setInt(handle, keys[kBaseID], base ? static_cast<std::int32_t>(base->GetFormID()) : 0);
    }
    if (has(kRefID)) {
        setInt(handle, keys[kRefID], static_cast<std::int32_t>(actor->GetFormID()));
    }
    const std::string shownName(NameOf(actor->GetDisplayFullName()));
    if (has(kName)) {
        const auto rank = participants ? actor->GetFactionRank(participants, isPlayer) : 0;
        putString(keys[kName], rank > 0 ? shownName + " " + std::to_string(rank) : shownName);
    }
    if (has(kIsPlayer)) {
        setBool(handle, keys[kIsPlayer], isPlayer);
    }
    if (has(kGender)) {
        setInt(handle, keys[kGender], builtFrom && builtFrom->IsFemale() ? 1 : 0);
    }
    if (has(kIsGhost)) {
        setBool(handle, keys[kIsGhost], GhostCheck(nullptr, actor) == 2);
    }
    if (!isPlayer) {
        if (has(kIsUnique)) {
            setBool(handle, keys[kIsUnique], base && base->IsUnique());
        }
        if (has(kHasOwnName)) {
            // A name a mod or quest gave this one person: it differs from both the name the game built for them and their base's name
            const std::string_view crowdName = builtFrom ? NameOf(builtFrom->GetName()) : std::string_view();
            const std::string_view baseName = base ? NameOf(base->GetName()) : std::string_view();
            const bool hasOwnName = !shownName.empty() && builtFrom && !SameText(shownName, crowdName) && !SameText(shownName, baseName);
            setBool(handle, keys[kHasOwnName], hasOwnName);
            if (hasOwnName && has(kCrowdName)) {
                putString(keys[kCrowdName], std::string(crowdName));
            }
        }
        if (has(kPlugin)) {
            // As MantellaVoiceClips' GetSourcePlugin and GetLocalFormID
            const auto* file = base ? base->GetFile(0) : nullptr;
            putString(keys[kPlugin], std::string(file ? file->GetFilename() : std::string_view()));
        }
        if (has(kLocalID)) {
            const auto id = base ? base->GetFormID() : 0;
            setInt(handle, keys[kLocalID], static_cast<std::int32_t>((id >> 24) == 0xFE ? (id & 0xFFF) : (id & 0xFFFFFF)));
        }
    }
    if (has(kInCombat)) {
        setBool(handle, keys[kInCombat], actor->IsInCombat());
    }
    if (keys.size() != kCountWithExtras) {
        return 1;
    }
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (has(kRace)) {
        putString(keys[kRace], PapyrusFormText("Race", actor->GetRace()));
    }
    if (has(kRelationshipRank)) {
        // As Papyrus's GetRelationshipRank: 4 for lovers down to -4 for archnemeses, 0 for acquaintances or no relationship
        const auto* relationship = base && player ? RE::BGSRelationship::GetRelationship(base, player->GetActorBase()) : nullptr;
        setInt(handle, keys[kRelationshipRank], relationship ? 4 - static_cast<std::int32_t>(relationship->level.underlying()) : 0);
    }
    if (has(kVoiceType)) {
        // Read straight from the person's base, as leveled people's base already holds what their template gave. Not through
        // GetObjectVoiceType: on 1.6.640 that call gave back the base's own address plus one instead of a voice type, which crashed the game.
        // Someone whose base has none, like the player, speaks with their race's voice for their sex, and Papyrus's GetVoiceType gives that
        const auto* npc = actor->GetActorBase();
        const RE::BGSVoiceType* voice = npc ? npc->voiceType : nullptr;
        if (!voice && npc) {
            const auto* race = actor->GetRace();
            voice = race ? race->defaultVoiceTypes[npc->IsFemale() ? 1 : 0] : nullptr;
        }
        putString(keys[kVoiceType], PapyrusFormText("VoiceType", voice));
    }
    if (has(kIsEnemy)) {
        const auto target = actor->GetActorRuntimeData().currentCombatTarget.get();
        setBool(handle, keys[kIsEnemy], player && target && target.get() == player);
    }
    return 2;
}

// Mantella's MantellaConversation.buildActorSetting for several people in one call, the part of it that reads the game: from Papyrus each
// person was about five calls, each waiting for the next frame, about 0.15 s a person. For each person a new dictionary with the plain
// values (FillActorBasics, with all 16 basicsKeys) and, under equipmentKeys[7], a dictionary of what they wear and hold (GetEquippedNames:
// armorSlots under equipmentKeys[0] to [4], the right and the left hand under [5] and [6], each only where its tracking option is on and
// something is there) and, for anyone but the player, the spells they can cast under equipmentKeys[8] (GetCastableSpellNames, spellCap
// places), as MantellaEquipmentDescriber.AddEquipmentDescription writes them. tracking: the 7 options for NPCs, then the 7 for the player.
// Their base is the one the reference was placed with, which Papyrus's GetActorBase and GetLeveledActorBase both give for someone who isn't
// leveled. Someone leveled (made from a leveled list, ExtraLeveledCreature), whose two bases differ, gets 0, as does an empty place: Papyrus
// builds them itself. Papyrus adds the custom values and checks the first people each session against the game's own answers.
// As many as people; an empty list means an older SKSE_HTTP.dll
std::vector<std::int32_t> BuildActorsDetails(RE::StaticFunctionTag*, std::vector<RE::Actor*> people, std::vector<std::string> basicsKeys,
                                             RE::TESFaction* participants, std::vector<std::int32_t> armorSlots,
                                             std::vector<std::string> equipmentKeys, std::vector<bool> tracking, std::int32_t spellCap) {
    std::vector<std::int32_t> handles(people.size(), 0);
    if (basicsKeys.size() != 16 || armorSlots.size() != 5 || equipmentKeys.size() != 9 || tracking.size() != 14) {
        return handles; // Each is built by Papyrus
    }
    for (auto& key : equipmentKeys) {
        toLowerCase(&key); // As setString, setStringArray and setNestedDictionary from Papyrus store them
    }
    for (std::size_t i = 0; i < people.size(); ++i) {
        auto* actor = people[i];
        if (!actor || actor->extraList.GetByType<RE::ExtraLeveledCreature>()) {
            continue;
        }
        auto* base = actor->GetActorBase();
        if (!base) {
            continue;
        }
        const int handle = createDictionary();
        if (FillActorBasics(nullptr, handle, basicsKeys, actor, base, base, participants) != 2) {
            continue;
        }
        const bool isPlayer = actor->IsPlayerRef();
        const std::size_t options = isPlayer ? 7 : 0;
        const int equipment = createDictionary();
        const auto worn = GetEquippedNames(nullptr, actor, armorSlots);
        for (std::size_t slot = 0; slot < 7 && slot < worn.size(); ++slot) {
            // As setString from Papyrus: a string that isn't valid UTF-8 isn't stored
            if (tracking[options + slot] && !worn[slot].empty() && test_utf8(worn[slot])) {
                setString(equipment, equipmentKeys[slot], worn[slot]);
            }
        }
        if (!isPlayer) {
            // As setStringArray from Papyrus: every place, the empty ones too, but a name that isn't valid UTF-8
            std::vector<std::string> spells;
            for (const auto& name : GetCastableSpellNames(nullptr, actor, base, spellCap)) {
                if (test_utf8(name)) {
                    spells.push_back(name);
                }
            }
            setStringArray(equipment, equipmentKeys[8], spells);
        }
        setNestedDictionary(handle, equipmentKeys[7], equipment);
        handles[i] = handle;
    }
    return handles;
}

// Mantella's MantellaConversation.UpdateNpcsInConversationArray in one call: whether each person in the conversation is in a fight, written
// under key into their actor settings (handles[i] is people[i]'s). From Papyrus it was three calls a person, each waiting for the next
// frame. 1 when done; 0, as from an older SKSE_HTTP.dll, and Papyrus asks for each itself
std::int32_t SetInCombatFlags(RE::StaticFunctionTag*, std::vector<std::int32_t> handles, std::vector<RE::TESForm*> people, std::string key) {
    toLowerCase(&key); // As setBool from Papyrus stores it
    const auto count = std::min(handles.size(), people.size());
    for (std::size_t i = 0; i < count; ++i) {
        auto* actor = people[i] ? people[i]->As<RE::Actor>() : nullptr;
        setBool(handles[i], key, actor && actor->IsInCombat()); // Someone gone is false, as IsInCombat on None gives in Papyrus
    }
    return 1;
}

// Mantella's MantellaConversation.BuildNearbyActorsContext, the people nearby for NPC actions, in one call: a dictionary for each person
// with their name and their distance from `from` in meters, set as an array in handle, if there is anyone. keys: the array, the name, the
// distance. From Papyrus it was two calls a person, each waiting for the next frame. 1 when done; 0, as from an older SKSE_HTTP.dll, when
// nothing was written, and Papyrus asks for each value itself
std::int32_t FillNearbyForActions(RE::StaticFunctionTag*, std::int32_t handle, std::vector<std::string> keys, std::vector<RE::Actor*> people,
                                  RE::TESObjectREFR* from) {
    if (!handle || !from || keys.size() != 3) {
        return 0;
    }
    for (auto& key : keys) {
        toLowerCase(&key); // As setString, setFloat and setNestedDictionariesArray from Papyrus store them
    }
    constexpr float toMeters = 1.0f / 71.0210f;
    const auto origin = from->GetPosition();
    std::vector<int> entries;
    for (auto* actor : people) {
        if (!actor) {
            continue;
        }
        const int entry = createDictionary();
        const std::string name(NameOf(actor->GetDisplayFullName()));
        if (test_utf8(name)) { // As setString from Papyrus: a string that isn't valid UTF-8 isn't stored
            setString(entry, keys[1], name);
        }
        setFloat(entry, keys[2], actor->GetPosition().GetDistance(origin) * toMeters);
        entries.push_back(entry);
    }
    if (!entries.empty()) {
        setArrayOfNestedDictionaries(handle, keys[0], entries);
    }
    return 1;
}

// Mantella's MantellaConversation.AddCurrentWeather and GetCurrentHourOfDay in one call, written into handle. Outdoors, the weather: a
// dictionary under keys[0] with its form ID as text (as Papyrus turns an Int into a string) under keys[1], and its kind under keys[2] (as
// Weather.GetClassification: 0 pleasant, 1 cloudy, 2 rainy, 3 snow, -1 none of these). The hour of the day, 0 to 23, under keys[3]. An empty
// keys[0] leaves out the weather, an empty keys[3] the hour. From Papyrus it was about six calls, each waiting for the next frame. 1 when
// done; 0, as from an older SKSE_HTTP.dll, when nothing was written, and Papyrus asks for each value itself
std::int32_t FillWeatherAndHour(RE::StaticFunctionTag*, std::int32_t handle, std::vector<std::string> keys, RE::Actor* player) {
    if (!handle || !player || keys.size() != 4) {
        return 0;
    }
    for (auto& key : keys) {
        toLowerCase(&key); // As setString, setInt and setNestedDictionary from Papyrus store them
    }
    if (!keys[0].empty()) {
        const auto* cell = player->GetParentCell();
        const bool isInterior = cell && cell->IsInteriorCell(); // As ObjectReference.IsInInterior
        auto* sky = RE::Sky::GetSingleton();
        const auto* weather = sky ? sky->currentWeather : nullptr; // As Weather.GetCurrentWeather
        if (!isInterior && weather) {
            using Flag = RE::TESWeather::WeatherDataFlag;
            const auto flags = weather->data.flags;
            std::int32_t kind = -1;
            if (flags.any(Flag::kPleasant)) {
                kind = 0;
            } else if (flags.any(Flag::kCloudy)) {
                kind = 1;
            } else if (flags.any(Flag::kRainy)) {
                kind = 2;
            } else if (flags.any(Flag::kSnow)) {
                kind = 3;
            }
            const int entry = createDictionary();
            setString(entry, keys[1], std::to_string(static_cast<std::int32_t>(weather->GetFormID())));
            setInt(entry, keys[2], kind);
            setNestedDictionary(handle, keys[0], entry);
        }
    }
    if (!keys[3].empty()) {
        if (const auto* calendar = RE::Calendar::GetSingleton()) {
            const float days = calendar->GetCurrentGameTime(); // As Utility.GetCurrentGameTime: days passed, the hour as the fraction
            setInt(handle, keys[3], static_cast<std::int32_t>(std::floor((days - std::floor(days)) * 24.0f)));
        }
    }
    return 1;
}

// true: runs at once, without waiting for the next frame. Only for functions that touch no game state: the dictionaries
// have their own lock, and the request goes out on its own thread. Every one of them waited a frame (~16 ms) before
// this, and building one person's details takes ~30 of them
bool Bind(RE::BSScript::IVirtualMachine* vm) {
    std::string className = "SKSE_HTTP";
    vm->RegisterFunction("sendLocalhostHttpRequest", className, sendLocalhostHttpRequest, true);

    vm->RegisterFunction("createDictionary", className, createDictionaryRelay, true);
    vm->RegisterFunction("clearAllDictionaries", className, clearAllDictionaries, true);

    vm->RegisterFunction("getString", className, getStringRelay, true);
    vm->RegisterFunction("getInt", className, getIntRelay, true);
    vm->RegisterFunction("getFloat", className, getFloatRelay, true);
    vm->RegisterFunction("getBool", className, getBoolRelay, true);
    vm->RegisterFunction("getNestedDictionary", className, getNestedDictionaryRelay, true);
    vm->RegisterFunction("getStringArray", className, getStringArrayRelay, true);
    vm->RegisterFunction("getIntArray", className, getIntArrayRelay, true);
    vm->RegisterFunction("getFloatArray", className, getFloatArrayRelay, true);
    vm->RegisterFunction("getBoolArray", className, getBoolArrayRelay, true);
    vm->RegisterFunction("getNestedDictionariesArray", className, getNestedDictionariesArrayRelay, true);

    vm->RegisterFunction("setString", className, setStringRelay, true);
    vm->RegisterFunction("setInt", className, setIntRelay, true);
    vm->RegisterFunction("setFloat", className, setFloatRelay, true);
    vm->RegisterFunction("setBool", className, setBoolRelay, true);
    vm->RegisterFunction("setNestedDictionary", className, setNestedDictionaryRelay, true);
    vm->RegisterFunction("setStringArray", className, setStringArrayRelay, true);
    vm->RegisterFunction("setIntArray", className, setIntArrayRelay, true);
    vm->RegisterFunction("setFloatArray", className, setFloatArrayRelay, true);
    vm->RegisterFunction("setBoolArray", className, setBoolArrayRelay, true);
    vm->RegisterFunction("setNestedDictionariesArray", className, setNestedDictionariesArrayRelay, true);
    vm->RegisterFunction("TakeScreenShot", className, TakeScreenShot);
    vm->RegisterFunction("GetVoiceType", className, GetVoiceType);
    vm->RegisterFunction("SetVoiceType", className, SetVoiceType);
    vm->RegisterFunction("RenameScreenshot", className, RenameScreenshot);
    vm->RegisterFunction("GetRaceDefaultVoiceType", className, GetRaceDefaultVoiceType);
    vm->RegisterFunction("SetRaceDefaultVoiceType", className, SetRaceDefaultVoiceType);

    vm->RegisterFunction("hasKey", className, hasKeyRelay, true);

    vm->RegisterFunction("GetNearbyActors", className, GetNearbyActors);
    vm->RegisterFunction("HasNearbyActors", className, HasNearbyActors);
    vm->RegisterFunction("FindPeopleNearby", className, FindPeopleNearby);
    vm->RegisterFunction("HasFindPeopleNearby", className, HasFindPeopleNearby);
    vm->RegisterFunction("GetDisplayNames", className, GetDisplayNames);
    vm->RegisterFunction("GetFormIDs", className, GetFormIDs);
    vm->RegisterFunction("GetCastableSpellNames", className, GetCastableSpellNames);
    vm->RegisterFunction("GetEquippedNames", className, GetEquippedNames);
    vm->RegisterFunction("GhostCheck", className, GhostCheck);
    vm->RegisterFunction("CountSameName", className, CountSameName);
    vm->RegisterFunction("CheckCanJoin", className, CheckCanJoin);
    vm->RegisterFunction("FillActorBasics", className, FillActorBasics);
    vm->RegisterFunction("BuildActorsDetails", className, BuildActorsDetails);
    vm->RegisterFunction("SetInCombatFlags", className, SetInCombatFlags);
    vm->RegisterFunction("FillNearbyForActions", className, FillNearbyForActions);
    vm->RegisterFunction("FillWeatherAndHour", className, FillWeatherAndHour);
    vm->RegisterFunction("GetUnavailableReasons", className, GetUnavailableReasons);
    vm->RegisterFunction("GetDistancesTo", className, GetDistancesTo);
    return true;
};

SKSEPluginLoad(const SKSE::LoadInterface* skse) {
    SKSE::Init(skse);
    //InitializeLogging();
    SKSE::GetPapyrusInterface()->Register(Bind);
    return true;
};