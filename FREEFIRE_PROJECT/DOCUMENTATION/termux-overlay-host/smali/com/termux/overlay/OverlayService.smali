.class public Lcom/termux/overlay/OverlayService;
.super Landroid/app/Service;
.source "OverlayService.java"

.field private overlayView:Lcom/termux/overlay/OverlayService$OverlayView;
.field private windowManager:Landroid/view/WindowManager;

.method public constructor <init>()V
    .registers 1
    invoke-direct {p0}, Landroid/app/Service;-><init>()V
    return-void
.end method

.method public onBind(Landroid/content/Intent;)Landroid/os/IBinder;
    .registers 2
    const/4 v0, 0x0
    return-object v0
.end method

.method public onCreate()V
    .registers 8

    invoke-super {p0}, Landroid/app/Service;->onCreate()V

    invoke-static {p0}, Landroid/provider/Settings;->canDrawOverlays(Landroid/content/Context;)Z
    move-result v0
    if-eqz v0, :cond_stop

    const-string v0, "window"
    invoke-virtual {p0, v0}, Landroid/app/Service;->getSystemService(Ljava/lang/String;)Ljava/lang/Object;
    move-result-object v0
    check-cast v0, Landroid/view/WindowManager;
    iput-object v0, p0, Lcom/termux/overlay/OverlayService;->windowManager:Landroid/view/WindowManager;

    new-instance v0, Lcom/termux/overlay/OverlayService$OverlayView;
    invoke-direct {v0, p0}, Lcom/termux/overlay/OverlayService$OverlayView;-><init>(Landroid/content/Context;)V
    iput-object v0, p0, Lcom/termux/overlay/OverlayService;->overlayView:Lcom/termux/overlay/OverlayService$OverlayView;

    const/4 v2, -0x1
    const/4 v3, -0x1
    const/16 v4, 0x7f6
    const/16 v5, 0x118
    const/4 v6, -0x3

    new-instance v1, Landroid/view/WindowManager$LayoutParams;
    invoke-direct/range {v1 .. v6}, Landroid/view/WindowManager$LayoutParams;-><init>(IIIII)V

    const/16 v2, 0x33
    iput v2, v1, Landroid/view/WindowManager$LayoutParams;->gravity:I

    iget-object v2, p0, Lcom/termux/overlay/OverlayService;->windowManager:Landroid/view/WindowManager;
    iget-object v3, p0, Lcom/termux/overlay/OverlayService;->overlayView:Lcom/termux/overlay/OverlayService$OverlayView;
    invoke-interface {v2, v3, v1}, Landroid/view/WindowManager;->addView(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V
    return-void

    :cond_stop
    invoke-virtual {p0}, Landroid/app/Service;->stopSelf()V
    return-void
.end method

.method public onStartCommand(Landroid/content/Intent;II)I
    .registers 5
    const/4 v0, 0x2
    return v0
.end method

.method public onDestroy()V
    .registers 3
    iget-object v0, p0, Lcom/termux/overlay/OverlayService;->windowManager:Landroid/view/WindowManager;
    iget-object v1, p0, Lcom/termux/overlay/OverlayService;->overlayView:Lcom/termux/overlay/OverlayService$OverlayView;
    if-eqz v0, :cond_done
    if-eqz v1, :cond_done
    invoke-interface {v0, v1}, Landroid/view/WindowManager;->removeView(Landroid/view/View;)V
    :cond_done
    invoke-super {p0}, Landroid/app/Service;->onDestroy()V
    return-void
.end method
