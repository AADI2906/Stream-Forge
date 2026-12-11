#include "topiccatalog.h"

#include "logger.h"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
using Json = nlohmann::json;

void send(httplib::Response& response, int status, const Json& body) {
    response.status = status;
    response.set_content(body.dump(), "application/json");
}

std::string requiredString(const Json& body, const char* name,
                           std::size_t maxLength, bool allowEmpty = false) {
    if (!body.contains(name) || !body.at(name).is_string()) {
        throw std::invalid_argument(std::string("Missing or invalid ") + name);
    }
    const auto value = body.at(name).get<std::string>();
    if ((!allowEmpty && value.empty()) || value.size() > maxLength ||
        value.find_first_of("\r\n") != std::string::npos) {
        throw std::invalid_argument(std::string("Invalid ") + name);
    }
    return value;
}

std::string requiredParam(const httplib::Request& request, const char* name,
                          std::size_t maxLength) {
    if (!request.has_param(name)) {
        throw std::invalid_argument(std::string("Missing ") + name);
    }
    const auto value = request.get_param_value(name);
    if (value.empty() || value.size() > maxLength ||
        value.find_first_of("\r\n") != std::string::npos) {
        throw std::invalid_argument(std::string("Invalid ") + name);
    }
    return value;
}

std::int64_t number(const std::string& value, const char* name) {
    std::int64_t result = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
        result < 0) {
        throw std::invalid_argument(std::string("Invalid ") + name);
    }
    return result;
}

Json eventJson(const Message& message) {
    return {{"userId", message.key}, {"type", message.type},
            {"eventTimeMs", message.eventTimeMs}, {"value", message.value},
            {"sequence", message.userSequence}};
}

template <typename Handler>
auto safely(Handler handler) {
    return [handler](const httplib::Request& request, httplib::Response& response) {
        try {
            handler(request, response);
        } catch (const std::invalid_argument& error) {
            send(response, 400, {{"error", error.what()}});
        } catch (const nlohmann::json::exception&) {
            send(response, 400, {{"error", "Invalid JSON field"}});
        } catch (const std::exception& error) {
            logEvent("ERROR", "http_request_failed", " reason=", error.what());
            send(response, 500, {{"error", "Internal server error"}});
        }
    };
}

int portFromEnvironment() {
    const char* configured = std::getenv("STREAMFORGE_PORT");
    if (!configured) {
        return 8080;
    }
    const auto port = number(configured, "STREAMFORGE_PORT");
    if (port == 0 || port > 65535) {
        throw std::invalid_argument("Invalid STREAMFORGE_PORT");
    }
    return static_cast<int>(port);
}
}

int main() {
    try {
        Broker broker;
        TopicCatalog catalog;
        catalog.load(broker);
        std::mutex brokerMutex;
        httplib::Server server;
        server.set_payload_max_length(128 * 1024);

        server.Get("/health", [](const auto&, auto& response) {
            send(response, 200, {{"status", "ok"}});
        });

        server.Post("/v1/topics", safely([&](const auto& request, auto& response) {
            const Json body = Json::parse(request.body);
            if (!body.is_object()) {
                throw std::invalid_argument("Expected JSON object");
            }
            const auto topic = requiredString(body, "name", 249);
            std::lock_guard<std::mutex> lock(brokerMutex);
            const bool created = catalog.create(broker, topic);
            send(response, created ? 201 : 200, {{"topic", topic}});
        }));

        server.Post("/v1/events", safely([&](const auto& request, auto& response) {
            const Json body = Json::parse(request.body);
            if (!body.is_object()) {
                throw std::invalid_argument("Expected JSON object");
            }
            const auto topic = requiredString(body, "topic", 249);
            const auto userId = requiredString(body, "userId", 256);
            const auto type = requiredString(body, "type", 128);
            const auto value = requiredString(body, "value", 65536, true);
            if (!body.contains("eventTimeMs") || !body.at("eventTimeMs").is_number_integer()) {
                throw std::invalid_argument("Missing or invalid eventTimeMs");
            }
            const auto eventTimeMs = body.at("eventTimeMs").get<std::int64_t>();
            if (eventTimeMs < 0) {
                throw std::invalid_argument("Invalid eventTimeMs");
            }
            std::lock_guard<std::mutex> lock(brokerMutex);
            if (!catalog.contains(topic)) {
                return send(response, 404, {{"error", "Topic not found"}});
            }
            broker.publish(topic, userId, value, type, eventTimeMs);
            send(response, 201, {{"stored", true}});
        }));

        server.Get("/v1/events/latest", safely([&](const auto& request, auto& response) {
            const auto topic = requiredParam(request, "topic", 249);
            const auto userId = requiredParam(request, "userId", 256);
            std::lock_guard<std::mutex> lock(brokerMutex);
            if (!catalog.contains(topic)) {
                return send(response, 404, {{"error", "Topic not found"}});
            }
            const auto latest = broker.latest(topic, userId);
            if (!latest) {
                return send(response, 404, {{"error", "Event not found"}});
            }
            send(response, 200, {{"event", eventJson(*latest)}});
        }));

        server.Get("/v1/events", safely([&](const auto& request, auto& response) {
            const auto topic = requiredParam(request, "topic", 249);
            const auto userId = requiredParam(request, "userId", 256);
            const auto type = requiredParam(request, "type", 128);
            const auto fromMs = number(requiredParam(request, "fromMs", 20), "fromMs");
            const auto toMs = number(requiredParam(request, "toMs", 20), "toMs");
            const auto limit = request.has_param("limit") ?
                number(requiredParam(request, "limit", 3), "limit") : 100;
            if (fromMs > toMs || limit < 1 || limit > 100) {
                throw std::invalid_argument("Invalid time range or limit");
            }
            std::lock_guard<std::mutex> lock(brokerMutex);
            if (!catalog.contains(topic)) {
                return send(response, 404, {{"error", "Topic not found"}});
            }
            Json events = Json::array();
            for (const auto& message : broker.findEvents(
                     topic, userId, type, fromMs, toMs, static_cast<int>(limit))) {
                events.push_back(eventJson(message));
            }
            send(response, 200, {{"events", std::move(events)}});
        }));

        const char* configuredHost = std::getenv("STREAMFORGE_HOST");
        const std::string host = configuredHost ? configuredHost : "127.0.0.1";
        const int port = portFromEnvironment();
        std::cout << "StreamForge listening on " << host << ':' << port << std::endl;
        return server.listen(host, port) ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << "Server startup failed: " << error.what() << '\n';
        return 1;
    }
}
