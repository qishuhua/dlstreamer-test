#pragma once
#include "identity.hpp"
#include <sqlite3.h>
#include <memory>
namespace identity {
class Database {
    sqlite3* db_=nullptr;
    void exec(const char* sql) {
        if(sqlite3_exec(db_,sql,nullptr,nullptr,nullptr)!=SQLITE_OK) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }
    }
    using Statement=std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)>;
    Statement prepare(const char* sql) {
        sqlite3_stmt* p=nullptr;
        if(sqlite3_prepare_v2(db_,sql,-1,&p,nullptr)!=SQLITE_OK) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }
        return Statement(p,sqlite3_finalize);
    }
    static void bind(sqlite3_stmt* s,int i,const std::string& value) {
        if(sqlite3_bind_text(s,i,value.c_str(),static_cast<int>(value.size()),SQLITE_TRANSIENT)!=SQLITE_OK) {
            throw std::runtime_error("database bind failed");
        }
    }
    static std::string column(sqlite3_stmt* s,int i) {
        auto* p=sqlite3_column_text(s,i);
        if(!p) {
            throw std::runtime_error("invalid gallery row");
        }
        return reinterpret_cast<const char*>(p);
    }
    void done(sqlite3_stmt* s) {
        if(sqlite3_step(s)!=SQLITE_DONE) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }
    }
public:
    explicit Database(const std::string& path) {
        if(sqlite3_open_v2(path.c_str(),&db_,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE,nullptr)!=SQLITE_OK) {
            if(db_) {
                sqlite3_close(db_);
            }
            throw std::runtime_error("cannot open gallery database");
        }
        try {
            sqlite3_busy_timeout(db_,5000);
            exec("PRAGMA foreign_keys=ON; PRAGMA secure_delete=ON;");
            exec("CREATE TABLE IF NOT EXISTS persons(id TEXT PRIMARY KEY,name TEXT NOT NULL);"
                 "CREATE TABLE IF NOT EXISTS embeddings(id INTEGER PRIMARY KEY,person_id TEXT NOT NULL REFERENCES persons(id) ON DELETE CASCADE,model TEXT NOT NULL,vector TEXT NOT NULL);");
        } catch(...) {
            sqlite3_close(db_);
            throw;
        }
    }
    Database(const Database&)=delete;
    Database& operator=(const Database&)=delete;
    ~Database() {
        sqlite3_close(db_);
    }
    void add(const std::string& id,const std::string& name,const Vector& vector) {
        if(id.empty()||id.size()>128||name.empty()||name.size()>256) {
            throw std::runtime_error("invalid person ID or name");
        }
        auto v=normalized(face::Json(vector));
        exec("BEGIN IMMEDIATE;");
        try {
            auto p=prepare("INSERT INTO persons(id,name) VALUES(?,?) ON CONFLICT(id) DO UPDATE SET name=excluded.name;");
            bind(p.get(),1,id);
            bind(p.get(),2,name);
            done(p.get());
            auto e=prepare("INSERT INTO embeddings(person_id,model,vector) VALUES(?,'omz-0095-aligned-v1',?);");
            bind(e.get(),1,id);
            bind(e.get(),2,face::Json(v).dump());
            done(e.get());
            exec("COMMIT;");
        } catch(...) {
            sqlite3_exec(db_,"ROLLBACK;",nullptr,nullptr,nullptr);
            throw;
        }
    }
    void remove(const std::string& id) {
        auto p=prepare("DELETE FROM persons WHERE id=?;");
        bind(p.get(),1,id);
        done(p.get());
    }
    Gallery load() {
        auto s=prepare("SELECT p.id,p.name,e.vector FROM persons p JOIN embeddings e ON p.id=e.person_id WHERE e.model='omz-0095-aligned-v1';");
        Gallery g;
        int rc;
        while((rc=sqlite3_step(s.get()))==SQLITE_ROW) {
            auto& p=g[column(s.get(),0)];
            p.name=column(s.get(),1);
            p.templates.push_back(normalized(face::Json::parse(column(s.get(),2))));
        }
        if(rc!=SQLITE_DONE) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }
        return g;
    }
};
}
