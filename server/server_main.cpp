// Local HTTP server exposing the pricing engine as JSON endpoints, for the static
// dashboard in server/static/. Not a production service: no auth, no TLS, no live
// market data. Run it, then open http://localhost:8080 in a browser.
#include <chrono>
#include <cstdio>
#include <exception>
#include <semaphore>

#include <httplib.h>

#include "api.hpp"

namespace api = riskengine::api;

namespace {

// One request already uses several threads, so more jobs at once would only slow each other down.
// The rest wait a moment, then are told to come back.
constexpr int kMaxJobs = 2;
constexpr std::chrono::seconds kMaxWait{3};
std::counting_semaphore<kMaxJobs> job_slots{kMaxJobs};

struct SlotRelease {
    ~SlotRelease() { job_slots.release(); }
};

void reply(httplib::Response& res, int status, const api::json& body) {
    res.status = status;
    res.set_content(body.dump(), "application/json");
}

httplib::Server::Handler endpoint(api::json (*run)(const api::json&)) {
    return [run](const httplib::Request& req, httplib::Response& res) {
        try {
            const api::json body = api::parse_body(req.body);
            if (!job_slots.try_acquire_for(kMaxWait)) {
                res.set_header("Retry-After", "5");
                return reply(res, 503, {{"error", "The engine is busy with other requests. Try again in a few seconds."}});
            }
            const SlotRelease release;
            reply(res, 200, run(body));
        } catch (const api::BadRequest& e) {
            reply(res, 400, {{"error", e.what()}});
        } catch (const std::exception& e) {
            std::fprintf(stderr, "%s failed: %s\n", req.path.c_str(), e.what());
            reply(res, 500, {{"error", "The engine failed on these numbers."}});
        }
    };
}

} // namespace

int main() {
    httplib::Server svr;
    svr.set_payload_max_length(4096);
    svr.set_read_timeout(5);
    svr.set_write_timeout(5);

    svr.Post("/price", endpoint(api::price));
    svr.Post("/var", endpoint(api::value_at_risk));

    svr.set_mount_point("/", RISKENGINE_STATIC_DIR);

    // Loopback only: this is a local tool with no authentication. Binding wider would expose
    // an unauthenticated service (and, combined with permissive CORS, invite DNS-rebinding
    // attacks from any page open in a browser on this machine) to the whole LAN.
    std::printf("RiskEngine-CPP dashboard: http://localhost:8080\n");
    if (!svr.listen("127.0.0.1", 8080)) {
        std::fprintf(stderr, "cannot listen on port 8080\n");
        return 1;
    }
    return 0;
}
