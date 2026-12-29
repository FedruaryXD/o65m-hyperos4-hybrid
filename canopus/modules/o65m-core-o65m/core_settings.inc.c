enum {
    CORE_EV_PREVIEW_GLASS    = 101u,
    CORE_EV_TOGGLE_SYS_HOOK  = 102u,
    CORE_EV_CYCLE_RADIUS     = 103u,
    CORE_EV_TEST_PILL        = 104u,
    CORE_EV_DEMO_MORPH       = 105u,
    CORE_EV_TOGGLE_SYS_EV    = 106u,
    CORE_EV_CLEAR_NOTIFY     = 107u,
    CORE_EV_REFRESH_HRV      = 108u,
    CORE_EV_TOGGLE_SYS_NOTIFY = 109u,
    CORE_EV_TOGGLE_SPRING_ANIM = 110u,
    CORE_EV_TOGGLE_MEDIA_ISLAND = 111u,
    CORE_EV_TEST_MEDIA_ISLAND  = 112u,
    CORE_EV_TOGGLE_STATUS_ISLAND = 113u,
    CORE_EV_TOGGLE_CC_BLUR = 114u,
    CORE_EV_SYS_VOL_UP5    = 115u,
    CORE_EV_SYS_VOL_DOWN5  = 116u,
    CORE_EV_GPS_TIME_SYNC  = 117u,
    CORE_EV_NTP_TIME_SYNC  = 118u,
    /* Retired 119/120 (legacy sxsznb update and auto-renew). Never reuse. */
    CORE_EV_EPH_CHECK = 133u,
    CORE_EV_EPH_EXPORT = 134u,
    CORE_EV_EPH_UPDATE = 135u,
    CORE_EV_EPH_TOGGLE_AUTO = 136u,
    CORE_EV_TOGGLE_STOCK_REC_WL = 121u,
    CORE_EV_GPS_DIAG_SNAP       = 122u,
    CORE_EV_TOGGLE_HONEYCOMB    = 123u,
    CORE_EV_HONEYCOMB_DIAG      = 124u,
    CORE_EV_OPEN_TOOLS          = 125u,
    CORE_EV_OPEN_GLASS_OPTS     = 126u,
    CORE_EV_TOGGLE_LIVE_BLUR    = 127u,
    CORE_EV_TOGGLE_LAUNCHER_BLUR = 128u,
    CORE_EV_TOGGLE_WIDGET_CARD_BLUR = 129u,
    CORE_EV_TOGGLE_NOTIFY_CARD_BLUR = 130u,
    CORE_EV_TOGGLE_NOTIFY_BLUR  = 131u,
    CORE_EV_TOGGLE_FG_DIAG      = 132u,
};

static int32_t core_add_switch(const struct canopus_context_v1 *ctx,
                               struct canopus_ui_tree_v1 *tree,
                               uint32_t key, const char *label, const char *detail,
                               uint32_t event_id, uint8_t checked)
{
    struct canopus_ui_switch_row_props_v1 sw = {
        sizeof(sw),
        label, fg_strlen(label),
        detail, fg_strlen(detail),
        event_id,
        checked ? 1u : 0u,
        1u
    };
    return ctx->ui->switch_row(tree, key, &sw);
}

static int32_t core_add_action(const struct canopus_context_v1 *ctx,
                               struct canopus_ui_tree_v1 *tree,
                               uint32_t key, const char *label, const char *detail,
                               uint32_t event_id)
{
    struct canopus_ui_action_row_props_v1 act = {
        sizeof(act),
        label, fg_strlen(label),
        detail, fg_strlen(detail),
        event_id,
        1u
    };
    return ctx->ui->action_row(tree, key, &act);
}

/* Both views build independent trees within the Manager's 32-node limit. */
static int32_t core_build_tools(const struct canopus_context_v1 *ctx,
                                struct canopus_ui_tree_v1 *tree)
{
    struct canopus_ui_navigation_page_props_v1 page = {
        sizeof(page), "诊断与演示", fg_strlen("诊断与演示")
    };
    struct canopus_ui_section_props_v1 sec = {
        sizeof(sec), "诊断与演示", fg_strlen("诊断与演示")
    };
    int32_t rc = ctx->ui->navigation_page(tree, 44u, &page);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->section(tree, 45u, &sec);
    if (rc == CANOPUS_UI_OK) {
        char diag_detail[64];
        if (g_gps_diag_last_size > 0u) {
            uint32_t p2 = fg_append_str(diag_detail, 0u, (uint32_t)sizeof(diag_detail), "gps_diag.log (");
            p2 = fg_append_u32(diag_detail, p2, (uint32_t)sizeof(diag_detail),
                               (g_gps_diag_last_size + 512u) / 1024u);
            (void)fg_append_str(diag_detail, p2, (uint32_t)sizeof(diag_detail), "KB) · 可在导出模块提交反馈站");
        } else {
            (void)fg_append_str(diag_detail, 0u, (uint32_t)sizeof(diag_detail),
                                "写入 /data/canopus/gps_diag.log");
        }
        rc = core_add_action(ctx, tree, 40u,
                             "采集 GPS 诊断日志",
                             diag_detail,
                             CORE_EV_GPS_DIAG_SNAP);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 42u,
                             "采集蜂窝结构诊断",
                             "写入 /data/honeycomb_diag",
                             CORE_EV_HONEYCOMB_DIAG);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 55u,
                             "星历只读深检",
                             "全量逐条校验 /data/user/gps",
                             CORE_EV_EPH_CHECK);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 56u,
                             "导出本地星历",
                             "仅存本机 /data/canopus/",
                             CORE_EV_EPH_EXPORT);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 29u,
                             "媒体超级岛演示", "上一首 / 暂停 / 下一首",
                             CORE_EV_TEST_MEDIA_ISLAND);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 21u,
                             "长文通知演示", "截断摘要与展开全文",
                             CORE_EV_TEST_PILL);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 22u,
                             "液态玻璃预览", "抓屏实时模糊卡片",
                             CORE_EV_PREVIEW_GLASS);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 26u,
                             "矢量形变演示", "60fps 硬件弹簧动画",
                             CORE_EV_DEMO_MORPH);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 27u,
                             "清空通知队列", "清除待触发提醒",
                             CORE_EV_CLEAR_NOTIFY);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    return rc;
}

static int32_t core_build_glass_opts(const struct canopus_context_v1 *ctx,
                                     struct canopus_ui_tree_v1 *tree)
{
    struct canopus_ui_navigation_page_props_v1 page = {
        sizeof(page), "液态玻璃开关", fg_strlen("液态玻璃开关")
    };
    struct canopus_ui_section_props_v1 sec = {
        sizeof(sec), "模糊分项开关", fg_strlen("模糊分项开关")
    };
    int32_t rc = ctx->ui->navigation_page(tree, 47u, &page);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->section(tree, 48u, &sec);
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 49u,
                             "实时动态模糊", "切换 /data/no_live_blur",
                             CORE_EV_TOGGLE_LIVE_BLUR, g_fg.live_blur_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 50u,
                             "应用列表模糊", "切换 /data/no_launcher_blur",
                             CORE_EV_TOGGLE_LAUNCHER_BLUR, g_fg.launcher_blur_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 51u,
                             "小组件卡片玻璃", "切换 /data/no_widget_card_blur",
                             CORE_EV_TOGGLE_WIDGET_CARD_BLUR, g_fg.wg_card_blur_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 52u,
                             "通知列表气泡玻璃", "切换 /data/no_notify_card_blur",
                             CORE_EV_TOGGLE_NOTIFY_CARD_BLUR, g_fg.notify_card_blur_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 53u,
                             "通知中心背景模糊", "切换 /data/no_notify_blur",
                             CORE_EV_TOGGLE_NOTIFY_BLUR, g_fg.notify_blur_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 54u,
                             "模糊结构诊断", "开启后用 rec_export 上传",
                             CORE_EV_TOGGLE_FG_DIAG, g_fg.fg_diag_enabled);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    return rc;
}

static int32_t core_render_ui(const struct canopus_context_v1 *ctx,
                              struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = (struct canopus_ui_tree_v1 *)0;
    static char fw_ver_buf[64];
    static char glass_buf[96];
    static char motion_buf[96];
    static char notify_buf[64];
    static char hrv_buf[64];
    const char *radius_detail;
    uint32_t pos = 0u;
    int32_t rc;

    if (!ctx || !ctx->ui || !ui) return -1;
    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || !tree) return rc;

    if (g_core.tools_open) {
        rc = core_build_tools(ctx, tree);
        if (rc != CANOPUS_UI_OK) {
            ctx->ui->tree_abort(tree);
            return rc;
        }
        return ctx->ui->tree_commit(tree);
    }
    if (g_core.glass_opts_open) {
        rc = core_build_glass_opts(ctx, tree);
        if (rc != CANOPUS_UI_OK) {
            ctx->ui->tree_abort(tree);
            return rc;
        }
        return ctx->ui->tree_commit(tree);
    }

    core_fw_ver_format(fw_ver_buf, (uint32_t)sizeof(fw_ver_buf));

    /* 1) Liquid Glass status */
    if (g_core.conflict_fg) {
        (void)fg_append_str(glass_buf, 0u, sizeof(glass_buf), "已退让 (检测到旧版)");
    } else {
        pos = fg_append_str(glass_buf, 0u, sizeof(glass_buf),
                            g_fg.hook_installed ? "运行中 · r=" : "待挂载 · r=");
        pos = fg_append_u32(glass_buf, pos, sizeof(glass_buf), g_fg.radius);
        pos = fg_append_str(glass_buf, pos, sizeof(glass_buf), " · ");
        pos = fg_append_u32(glass_buf, pos, sizeof(glass_buf), g_fg.last_cost_ms);
        (void)fg_append_str(glass_buf, pos, sizeof(glass_buf), "ms");
    }

    /* 2) VelaMotion / HyperIsland status */
    if (g_core.conflict_mvg) {
        (void)mvg_append_str(motion_buf, 0u, sizeof(motion_buf), "已退让 (检测到旧版)");
    } else {
        pos = mvg_append_str(motion_buf, 0u, sizeof(motion_buf), "通知 ");
        pos = mvg_append_u32(motion_buf, pos, sizeof(motion_buf), g_mvg.sys_notify_intercepted);
        pos = mvg_append_str(motion_buf, pos, sizeof(motion_buf), " · 弹簧 ");
        (void)mvg_append_u32(motion_buf, pos, sizeof(motion_buf), g_mvg.spring_upgraded_count);
    }

    /* 3) NotifyBridge status */
    pos = nb_append_str(notify_buf, 0u, sizeof(notify_buf), "队列 ");
    pos = nb_append_i64(notify_buf, pos, sizeof(notify_buf),
                        (int64_t)nb_count_active_tasks((const char *)0));
    pos = nb_append_str(notify_buf, pos, sizeof(notify_buf), " · 推送 ");
    (void)nb_append_i64(notify_buf, pos, sizeof(notify_buf), (int64_t)g_nb.fired_count);

    /* 4) Built-in HRV status */
    if (g_core_hrv.disabled_by_flag) {
        (void)fg_append_str(hrv_buf, 0u, sizeof(hrv_buf), "已暂停");
    } else if (g_core_hrv.has_record) {
        pos = fg_append_str(hrv_buf, 0u, sizeof(hrv_buf), "RMSSD ");
        pos = fg_append_u32(hrv_buf, pos, sizeof(hrv_buf), g_core_hrv.latest_rmssd);
        pos = fg_append_str(hrv_buf, pos, sizeof(hrv_buf), "ms (");
        pos = fg_append_u32(hrv_buf, pos, sizeof(hrv_buf), g_core_hrv.record_count);
        (void)fg_append_str(hrv_buf, pos, sizeof(hrv_buf), "条)");
    } else {
        (void)fg_append_str(hrv_buf, 0u, sizeof(hrv_buf), "运行中 · 暂无记录");
    }

    if (g_fg.radius <= 3u) radius_detail = "当前: 轻 (r=3)";
    else if (g_fg.radius <= 6u) radius_detail = "当前: 中 (r=6)";
    else radius_detail = "当前: 强 (r=10)";

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "HyperOS 4 核心引擎", fg_strlen("HyperOS 4 核心引擎")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }

    /* Section 1: Core Status */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "运行状态 v" O65M_CORE_MODULE_VERSION, fg_strlen("运行状态 v" O65M_CORE_MODULE_VERSION)
        };
        rc = ctx->ui->section(tree, 10u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st0 = {
            sizeof(st0), "系统版本", fg_strlen("系统版本"),
            fw_ver_buf, fg_strlen(fw_ver_buf)
        };
        rc = ctx->ui->status_row(tree, 31u, &st0);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st1 = {
            sizeof(st1), "液态玻璃", fg_strlen("液态玻璃"),
            glass_buf, fg_strlen(glass_buf)
        };
        rc = ctx->ui->status_row(tree, 11u, &st1);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st2 = {
            sizeof(st2), "超级岛 2.0", fg_strlen("超级岛 2.0"),
            motion_buf, fg_strlen(motion_buf)
        };
        rc = ctx->ui->status_row(tree, 12u, &st2);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st3 = {
            sizeof(st3), "通知桥", fg_strlen("通知桥"),
            notify_buf, fg_strlen(notify_buf)
        };
        rc = ctx->ui->status_row(tree, 13u, &st3);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st4 = {
            sizeof(st4), "内置 HRV", fg_strlen("内置 HRV"),
            hrv_buf, fg_strlen(hrv_buf)
        };
        rc = ctx->ui->status_row(tree, 14u, &st4);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    /* Section 2: Native Toggle Switches */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "功能开关", fg_strlen("功能开关")
        };
        rc = ctx->ui->section(tree, 15u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 18u,
                             "全局弹簧动效", "HyperOS 4 阻尼手感",
                             CORE_EV_TOGGLE_SPRING_ANIM, g_mvg.spring_anim_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 19u,
                             "媒体常驻岛", "下滑展开 · 双击进音乐",
                             CORE_EV_TOGGLE_MEDIA_ISLAND, g_mvg.media_island_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 30u,
                             "状态变化超级岛", "静音 / 音量 / 亮度弹窗",
                             CORE_EV_TOGGLE_STATUS_ISLAND, g_mvg.status_island_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 20u,
                             "系统通知转超级岛", "摘要截断，点开全文",
                             CORE_EV_TOGGLE_SYS_NOTIFY, g_mvg.sys_notify_island_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 23u,
                             "系统浮层液态玻璃", "实时高斯模糊浮层",
                             CORE_EV_TOGGLE_SYS_HOOK, g_fg.sys_hook_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 32u,
                             "控制中心模糊背景", "表盘预渲染 · 零延迟滑出",
                             CORE_EV_TOGGLE_CC_BLUR, g_fg.cc_blur_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 25u,
                             "充电 / 心率胶囊", "开启增加后台唤醒",
                             CORE_EV_TOGGLE_SYS_EV, g_mvg.sys_events_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *srec_detail = !g_stock_rec.enabled
            ? "已关闭"
            : (g_stock_rec.wl_held ? "保活锁定中 · 息屏不断录" : "监听原厂录音 · 自动唤醒锁");
        rc = core_add_switch(ctx, tree, 39u,
                             "原厂录音息屏保活", srec_detail,
                             CORE_EV_TOGGLE_STOCK_REC_WL, g_stock_rec.enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *hc_detail = g_hc.enabled
            ? (g_hc.attached ? "已挂载应用列表 · 拖拽平移" : "已开启 · 打开应用列表生效")
            : "默认关闭 · /data/enable_honeycomb";
        rc = core_add_switch(ctx, tree, 41u,
                             "蜂窝应用视图 (实验)", hc_detail,
                             CORE_EV_TOGGLE_HONEYCOMB, g_hc.enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 24u,
                             "模糊强度", radius_detail,
                             CORE_EV_CYCLE_RADIUS);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 46u,
                             "液态玻璃开关", "实时/列表/小组件/通知与诊断",
                             CORE_EV_OPEN_GLASS_OPTS);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    /* Section 3: System tools */
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "系统工具", fg_strlen("系统工具")
        };
        rc = ctx->ui->section(tree, 16u, &sec);
    }
    {
        char vol_detail[48];
        uint32_t vp = fg_append_str(vol_detail, 0u, sizeof(vol_detail), "当前 ");
        vp = fg_append_u32(vol_detail, vp, sizeof(vol_detail), (uint32_t)g_mvg.sys_vol_pct);
        (void)fg_append_str(vol_detail, vp, sizeof(vol_detail), "% (Q8 媒体/视频/运动)");
        if (rc == CANOPUS_UI_OK) {
            rc = core_add_action(ctx, tree, 33u,
                                 "100级系统音量 +5%", vol_detail,
                                 CORE_EV_SYS_VOL_UP5);
        }
        if (rc == CANOPUS_UI_OK) {
            rc = core_add_action(ctx, tree, 34u,
                                 "100级系统音量 -5%", vol_detail,
                                 CORE_EV_SYS_VOL_DOWN5);
        }
    }
    if (rc == CANOPUS_UI_OK) {
        char gps_detail[64];
        gps_sync_format_detail(gps_detail, sizeof(gps_detail));
        rc = core_add_action(ctx, tree, 35u,
                             (g_gps.state == GPS_ST_SEARCHING || g_gps.state == GPS_ST_NTP_SYNCING)
                                 ? "停止对时" : "GPS 卫星对时",
                             gps_detail,
                             CORE_EV_GPS_TIME_SYNC);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 36u,
                             (g_gps.state == GPS_ST_NTP_SYNCING) ? "停止 NTP 对时" : "阿里云 NTP 网络对时",
                             "直连 ntp.aliyun.com (室内免搜星兜底)",
                             CORE_EV_NTP_TIME_SYNC);
    }
    if (rc == CANOPUS_UI_OK) {
        char eph_detail[64];
        eph_sync_format_detail(eph_detail, sizeof(eph_detail));
        rc = core_add_action(ctx, tree, 37u,
                             (g_eph.state == EPH_ST_RUNNING || g_eph.state == EPH_ST_CANCEL)
                                 ? "停止星历更新" : "更新星历 (eSIM/BtNet)",
                             eph_detail, CORE_EV_EPH_UPDATE);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_switch(ctx, tree, 38u,
                             "自动续期星历 (eSIM)",
                             g_eph.auto_enabled ? "余<24h每6h静默续期 · 校验落盘" : "已关闭 · 仅手动更新",
                             CORE_EV_EPH_TOGGLE_AUTO, g_eph.auto_enabled);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 43u, "诊断与演示",
                             "GPS、蜂窝视图、超级岛与通知", CORE_EV_OPEN_TOOLS);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = core_add_action(ctx, tree, 28u,
                             "刷新 HRV 状态", "读取最近 RMSSD",
                             CORE_EV_REFRESH_HRV);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc == CANOPUS_UI_OK) return ctx->ui->tree_commit(tree);
    ctx->ui->tree_abort(tree);
    return rc;
}
