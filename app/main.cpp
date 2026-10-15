#include "broker.h"
#include "consumer.h"

#include <chrono>
#include <iostream>

int main() {
    Broker broker;
    broker.createTopic("security-events", 2);

    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
    broker.publish("security-events", "user-8", "signed in", "LOGIN", now);
    broker.publish("security-events", "user-8", "signed out", "LOGOUT", now + 1);

    const auto latest = broker.latest("security-events", "user-8");
    if (latest) {
        std::cout << "Latest for user-8: " << latest->type
                  << " (sequence " << latest->userSequence << ")\n";
    }
    std::cout << "Logins found: "
              << broker.findEvents("security-events", "user-8", "LOGIN",
                                   now, now, 10).size() << '\n';

    for (int messageLogId = 0; messageLogId < 2; ++messageLogId) {
        Consumer consumer(broker, "security-events", messageLogId);

        std::cout << "Message log " << messageLogId << ":\n";
        for (const Message& message : consumer.poll(2)) {
            std::cout << message.offset << " | "
                      << message.key << " | "
                      << message.value << '\n';
        }

        std::cout << "Next offset: "
                  << consumer.currentOffset() << "\n\n";
    }
}
