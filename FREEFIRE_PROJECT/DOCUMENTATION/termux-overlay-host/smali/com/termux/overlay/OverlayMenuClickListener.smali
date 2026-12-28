.class public final Lcom/termux/overlay/OverlayMenuClickListener;
.super Ljava/lang/Object;
.implements Landroid/view/MenuItem$OnMenuItemClickListener;
.source "OverlayMenuClickListener.java"

.field private final context:Landroid/content/Context;

.method public constructor <init>(Landroid/content/Context;)V
    .locals 0

    invoke-direct {p0}, Ljava/lang/Object;-><init>()V
    iput-object p1, p0, Lcom/termux/overlay/OverlayMenuClickListener;->context:Landroid/content/Context;
    return-void
.end method

.method public onMenuItemClick(Landroid/view/MenuItem;)Z
    .locals 3

    new-instance v0, Landroid/content/Intent;
    iget-object v1, p0, Lcom/termux/overlay/OverlayMenuClickListener;->context:Landroid/content/Context;
    const-class v2, Lcom/termux/overlay/OverlayService;
    invoke-direct {v0, v1, v2}, Landroid/content/Intent;-><init>(Landroid/content/Context;Ljava/lang/Class;)V

    invoke-virtual {v1, v0}, Landroid/content/Context;->startService(Landroid/content/Intent;)Landroid/content/ComponentName;

    const/4 v0, 0x1
    return v0
.end method
