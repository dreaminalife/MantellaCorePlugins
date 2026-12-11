#include <SKSE_HTTP_TypedDictionary.h>

namespace SKSE_HTTP_TypedDictionary
{
    std::unordered_map<int, std::shared_ptr<TypedDictionary>> dicNestedDictionariesValues;
    int counter = 0;
    std::recursive_mutex dictionariesMutex;
   
    int createDictionary(){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        int currentCounter = counter;
        dicNestedDictionariesValues[currentCounter] = std::make_shared<TypedDictionary>();
        counter++;
        return currentCounter;
    };

    void clearAll() {
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        try {
            for (auto& [key, value] : dicNestedDictionariesValues) {
                if (value) {
                    value.reset();
                }
            }
            dicNestedDictionariesValues.clear();
        } catch (...){
        }
    };

    // Whether the value under @key is of typeName. Reading text or a list out of a value of another type reads past it and crashes the
    // game, so getString and the list getters give their default then. The numbers and true/false are read as before. The caller holds
    // the lock
    static bool holds(int object, const std::string& key, std::string_view typeName) {
        const auto dict = dicNestedDictionariesValues.find(object);
        if (dict == dicNestedDictionariesValues.end() || !dict->second) {
            return false;
        }
        const auto element = dict->second->_dicElements.find(key);
        return element != dict->second->_dicElements.end() && element->second && element->second->getTypeName() == typeName;
    }

    // Returns the value associated with the @key. If not, returns @default value
    std::string getString(int object, std::string key, std::string defaultValue){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (holds(object, key, "string")) {
            return dicNestedDictionariesValues[object]->getString(key);
        }
        return defaultValue;
    };
    int getInt(int object, std::string key, int defaultValue){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object] &&
            dicNestedDictionariesValues[object]->hasElement(key)) {
            return dicNestedDictionariesValues[object]->getInt(key);
        }
        return defaultValue;
    };
    float getFloat(int object, std::string key, float defaultValue){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object] &&
            dicNestedDictionariesValues[object]->hasElement(key)) {
            return dicNestedDictionariesValues[object]->getFloat(key);
        }
        return defaultValue;
    };
    bool getBool(int object, std::string key, bool defaultValue){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object] &&
            dicNestedDictionariesValues[object]->hasElement(key)) {
            return dicNestedDictionariesValues[object]->getBool(key);
        }
        return defaultValue;
    };
    int getNestedDictionary(int object, std::string key, int defaultValue){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object] &&
            dicNestedDictionariesValues[object]->hasElement(key)) {
            return dicNestedDictionariesValues[object]->getNestedDictionary(key);
        }
        return defaultValue;
    };

    std::vector<std::string> getStringArray(int object, std::string key){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (holds(object, key, "stringArray")) {
            return dicNestedDictionariesValues[object]->getStringArray(key);
        }
        return std::vector<std::string>();
    };
    std::vector<int> getIntArray(int object, std::string key){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (holds(object, key, "intArray")) {
            return dicNestedDictionariesValues[object]->getIntArray(key);
        }
        return std::vector<int>();
    };
    std::vector<float> getFloatArray(int object, std::string key){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (holds(object, key, "floatArray")) {
            return dicNestedDictionariesValues[object]->getFloatArray(key);
        }
        return std::vector<float>();
    };
    std::vector<bool> getBoolArray(int object, std::string key){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (holds(object, key, "boolArray")) {
            return dicNestedDictionariesValues[object]->getBoolArray(key);
        }
        return std::vector<bool>();
    };
    std::vector<int> getArrayOfNestedDictionaries(int object, std::string key){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (holds(object, key, "NestedDictionaryArray")) {
            return dicNestedDictionariesValues[object]->getArrayOfNestedDictionaries(key);
        }
        return std::vector<int>();
    };

    // Inserts @key: @value pair. Replaces existing pair with the same @key

    void setString(int object, std::string key, std::string value){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object])
            dicNestedDictionariesValues[object]->setString(key, value);
    }
    void setInt(int object, std::string key, int value){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object])
            dicNestedDictionariesValues[object]->setInt(key, value);
    }
    void setFloat(int object, std::string key, float value){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object])
            dicNestedDictionariesValues[object]->setFloat(key, value);
    }
    void setBool(int object, std::string key, bool value){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object])
            dicNestedDictionariesValues[object]->setBool(key, value);
    }
    void setNestedDictionary(int object, std::string key, int value){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object])
            dicNestedDictionariesValues[object]->setNestedDictionary(key, value);
    }

    void setStringArray(int object, std::string key, std::vector<std::string> value){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object])
            dicNestedDictionariesValues[object]->setStringArray(key, value);
    }
    void setIntArray(int object, std::string key, std::vector<int> value){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object])
            dicNestedDictionariesValues[object]->setIntArray(key, value);
    }
    void setFloatArray(int object, std::string key, std::vector<float> value){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object])
            dicNestedDictionariesValues[object]->setFloatArray(key, value);
    }
    void setBoolArray(int object, std::string key, std::vector<bool> value){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object])
            dicNestedDictionariesValues[object]->setBoolArray(key, value);
    }
    void setArrayOfNestedDictionaries(int object, std::string key, std::vector<int> value){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object])
            dicNestedDictionariesValues[object]->setArrayOfNestedDictionaries(key, value);
    }
    //  Returns true, if the container has @key: value pair
    bool hasKey(int object, std::string key){
        std::lock_guard<std::recursive_mutex> lock(dictionariesMutex);
        if (dicNestedDictionariesValues.contains(object) && dicNestedDictionariesValues[object] &&
            dicNestedDictionariesValues[object]->hasElement(key))
            return true;
        return false;
    }

    
}