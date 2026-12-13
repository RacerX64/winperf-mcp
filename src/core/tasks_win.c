/*
 * tasks_win.c - startup_read_tasks (startup_parts.h): scheduled tasks that run at logon or
 * at boot, through the Task Scheduler 2.0 COM interfaces.
 *
 * Sources (Microsoft Learn, read 2026-11-28): ITaskService (Connect with empty VARIANTs
 * connects to the local computer as the current user), ITaskFolder::GetTasks with
 * TASK_ENUM_HIDDEN, ITaskFolder::GetFolders, IRegisteredTaskCollection / ITaskFolderCollection
 * (get_Item takes a 1-based index), IRegisteredTask (get_Path, get_State, get_Definition),
 * ITaskDefinition (get_Triggers, get_Actions), ITrigger::get_Type (TASK_TRIGGER_BOOT,
 * TASK_TRIGGER_LOGON), IAction::get_Type, IExecAction (get_Path, get_Arguments).
 * COLLECTOR_NOTES section 15.
 *
 * Read only: no task is run, changed or registered. A task whose definition the user may
 * not read is counted in tasks_unreadable, never retried with other rights.
 *
 * C note: a BSTR is COM's string type: a wide string whose length is stored just before it.
 * Strings COM hands out must be freed with SysFreeString; a VARIANT is a tagged value
 * (vt says which member is set) that COM uses for "any type" arguments.
 */
#define COBJMACROS
#include <windows.h>
#include <oleauto.h>
#include <taskschd.h>

#include <stdio.h>
#include <string.h>

#include "core/startup_parts.h"

#define MAX_DEPTH 8u /* folder nesting followed at most this deep */

static void record(arena *a, startup_list *l, IRegisteredTask *task, ITaskDefinition *def, bool logon, bool boot,
                   wp_status *st)
{
    startup_item *it = startup_new_item(l, SRC_TASK);
    BSTR path = NULL, name = NULL;
    TASK_STATE state = TASK_STATE_UNKNOWN;
    IActionCollection *actions = NULL;
    LONG n = 0, i;

    if (it == NULL) {
        return;
    }
    it->task_logon = logon;
    it->task_boot = boot;
    if (SUCCEEDED(IRegisteredTask_get_Path(task, &path)) && path != NULL) {
        it->task_path = startup_clean_w(a, path, STARTUP_EXE_MAX);
        it->task_path_raw = startup_raw_w(a, path); /* Phase 12a: for the tool's masks */
    }
    if (SUCCEEDED(IRegisteredTask_get_Name(task, &name)) && name != NULL) {
        it->name = startup_clean_w(a, name, STARTUP_NAME_MAX);
        it->name_raw = startup_raw_w(a, name);
    }
    if (SUCCEEDED(IRegisteredTask_get_State(task, &state))) {
        it->task_state = (int)state;
    }
    it->state = state == TASK_STATE_DISABLED ? ST_DISABLED : (state == TASK_STATE_UNKNOWN ? ST_UNKNOWN : ST_ENABLED);
    /* the first program the task starts */
    if (SUCCEEDED(ITaskDefinition_get_Actions(def, &actions)) && SUCCEEDED(IActionCollection_get_Count(actions, &n))) {
        for (i = 1; i <= n; i++) {
            IAction *act = NULL;
            IExecAction *ex = NULL;
            TASK_ACTION_TYPE type;
            BSTR exe = NULL, args = NULL;
            bool done = false;
            if (SUCCEEDED(IActionCollection_get_Item(actions, i, &act)) && SUCCEEDED(IAction_get_Type(act, &type)) &&
                type == TASK_ACTION_EXEC && SUCCEEDED(IAction_QueryInterface(act, &IID_IExecAction, (void **)&ex)) &&
                SUCCEEDED(IExecAction_get_Path(ex, &exe)) && exe != NULL) {
                wchar_t cmd[2048];
                (void)IExecAction_get_Arguments(ex, &args);
                (void)_snwprintf_s(cmd, sizeof cmd / sizeof cmd[0], _TRUNCATE,
                                   args != NULL && args[0] != 0 ? L"\"%ls\" %ls" : L"\"%ls\"", exe, args != NULL ? args : L"");
                if (!startup_set_command(a, it, cmd)) {
                    *st = WP_ERR_NOMEM;
                }
                done = true;
            }
            if (exe != NULL) SysFreeString(exe);
            if (args != NULL) SysFreeString(args);
            if (ex != NULL) IExecAction_Release(ex);
            if (act != NULL) IAction_Release(act);
            if (done) break;
        }
    }
    if ((path != NULL && it->task_path == NULL) || (name != NULL && it->name == NULL)) {
        *st = WP_ERR_NOMEM; /* startup_clean_w returns NULL only when the arena is full */
    }
    if (it->name == NULL) it->name = "";
    if (it->task_path == NULL) it->task_path = "";
    if (actions != NULL) IActionCollection_Release(actions);
    if (path != NULL) SysFreeString(path);
    if (name != NULL) SysFreeString(name);
}

/* Logon / boot triggers of one task; a refused definition is counted, not retried. */
static void one_task(arena *a, startup_list *l, IRegisteredTask *task, wp_status *st)
{
    ITaskDefinition *def = NULL;
    ITriggerCollection *triggers = NULL;
    LONG n = 0, i;
    bool logon = false, boot = false;

    if (FAILED(IRegisteredTask_get_Definition(task, &def)) || def == NULL) {
        l->tasks_unreadable++;
        return;
    }
    if (SUCCEEDED(ITaskDefinition_get_Triggers(def, &triggers)) && SUCCEEDED(ITriggerCollection_get_Count(triggers, &n))) {
        for (i = 1; i <= n; i++) {
            ITrigger *t = NULL;
            TASK_TRIGGER_TYPE2 type;
            if (SUCCEEDED(ITriggerCollection_get_Item(triggers, i, &t)) && SUCCEEDED(ITrigger_get_Type(t, &type))) {
                logon = logon || type == TASK_TRIGGER_LOGON;
                boot = boot || type == TASK_TRIGGER_BOOT;
            }
            if (t != NULL) ITrigger_Release(t);
        }
    }
    if (logon || boot) {
        record(a, l, task, def, logon, boot, st);
    }
    if (triggers != NULL) ITriggerCollection_Release(triggers);
    ITaskDefinition_Release(def);
}

static void walk(arena *a, startup_list *l, ITaskFolder *folder, unsigned depth, wp_status *st)
{
    IRegisteredTaskCollection *tasks = NULL;
    ITaskFolderCollection *subs = NULL;
    LONG n = 0, i;

    if (SUCCEEDED(ITaskFolder_GetTasks(folder, TASK_ENUM_HIDDEN, &tasks)) &&
        SUCCEEDED(IRegisteredTaskCollection_get_Count(tasks, &n))) {
        for (i = 1; i <= n && *st == WP_OK && !l->cut; i++) {
            IRegisteredTask *task = NULL;
            VARIANT idx;
            VariantInit(&idx);
            idx.vt = VT_I4;
            idx.lVal = i;
            if (SUCCEEDED(IRegisteredTaskCollection_get_Item(tasks, idx, &task)) && task != NULL) {
                one_task(a, l, task, st);
                IRegisteredTask_Release(task);
            }
        }
    }
    if (tasks != NULL) IRegisteredTaskCollection_Release(tasks);
    if (depth >= MAX_DEPTH) {
        return;
    }
    n = 0;
    if (SUCCEEDED(ITaskFolder_GetFolders(folder, 0, &subs)) && SUCCEEDED(ITaskFolderCollection_get_Count(subs, &n))) {
        for (i = 1; i <= n && *st == WP_OK && !l->cut; i++) {
            ITaskFolder *sub = NULL;
            VARIANT idx;
            VariantInit(&idx);
            idx.vt = VT_I4;
            idx.lVal = i;
            if (SUCCEEDED(ITaskFolderCollection_get_Item(subs, idx, &sub)) && sub != NULL) {
                walk(a, l, sub, depth + 1u, st);
                ITaskFolder_Release(sub);
            }
        }
    }
    if (subs != NULL) ITaskFolderCollection_Release(subs);
}

wp_status startup_read_tasks(arena *a, startup_list *l)
{
    ITaskService *svc = NULL;
    ITaskFolder *root = NULL;
    VARIANT empty;
    BSTR slash = SysAllocString(L"\\");
    HRESULT hr;
    wp_status st = WP_OK;

    VariantInit(&empty);
    hr = CoCreateInstance(&CLSID_TaskScheduler, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskService, (void **)&svc);
    if (SUCCEEDED(hr)) hr = ITaskService_Connect(svc, empty, empty, empty, empty);
    if (SUCCEEDED(hr)) hr = slash != NULL ? ITaskService_GetFolder(svc, slash, &root) : E_OUTOFMEMORY;
    if (SUCCEEDED(hr)) {
        walk(a, l, root, 0, &st);
    } else {
        l->source_error[SRC_TASK] = (uint32_t)hr;
    }
    if (root != NULL) ITaskFolder_Release(root);
    if (svc != NULL) ITaskService_Release(svc);
    if (slash != NULL) SysFreeString(slash);
    return st;
}
