// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "types.hpp"
#include <atomic>
#include <filesystem>
#include <memory>
#include <stop_token>

namespace csol::persistence {
struct PgOptions {
    // libpq service name resolves an operator-owned pg_service.conf. Secrets
    // belong in its private passfile; no password field, argv or cvar exists.
    std::string service="goldcraft";
    // Explicit numeric address avoids blocking DNS inside libpq startup.
    // Empty is disabled. Actual address comes only from private server config.
    std::string hostAddress;
    std::chrono::milliseconds connectTimeout{4000},queryTimeout{4000};
    EventId ledger;
    // Only the server-local installer selects this form. A deployment using
    // an explicit private root keeps its existing libpq service unchanged.
    std::string localPort, localPassfile;
};
class Store {
public:
    virtual ~Store()=default;
    // The default applies to legacy stores without a readiness query.
    virtual std::optional<Outcome> Check(std::stop_token) { return {}; }
    // Read by the background worker only. The default keeps standalone
    // transactional stores usable without the PostgreSQL capability probe.
    virtual bool SupportsCoinDebit() const { return true; }
    virtual Reply Execute(const Request&,std::stop_token)=0;
};
std::unique_ptr<Store> MakePostgresStore(PgOptions);
}
