#pragma once

#include "mindweave/core/audit.hpp"
#include "mindweave/core/configuration.hpp"
#include "mindweave/core/identity.hpp"
#include "mindweave/core/permissions.hpp"
#include "mindweave/core/result.hpp"

namespace mindweave::core {

// Aggregate header for MINDWEAVE Universal Core storage interfaces.
// Future PostgreSQL (central) and SQLite (local/offline) backends implement
// IConfigurationStore, IIdentityStore, IRoleStore, IAuditSink, and IUnitOfWork.

class IUnitOfWork {
public:
    virtual ~IUnitOfWork() = default;

    virtual void begin() = 0;
    virtual VoidResult commit() = 0;
    virtual void rollback() = 0;
};

} // namespace mindweave::core
