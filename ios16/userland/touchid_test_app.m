#import <LocalAuthentication/LocalAuthentication.h>
#import <UIKit/UIKit.h>

extern NSDictionary *TouchIDReadinessReport(void);

@interface TouchIDTestController : UIViewController
@property (strong) UILabel *status;
@property (strong) UILabel *detail;
@property (strong) UIButton *verifyButton;
@property (strong) LAContext *attempt;
@end

@implementation TouchIDTestController
- (void)viewDidLoad
{
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.systemBackgroundColor;
    UILabel *title = [[UILabel alloc] init];
    title.font = [UIFont preferredFontForTextStyle:UIFontTextStyleLargeTitle];
    title.text = @"Prueba de Touch ID";

    self.status = [[UILabel alloc] init];
    self.status.font = [UIFont preferredFontForTextStyle:UIFontTextStyleHeadline];
    self.status.numberOfLines = 0;
    self.detail = [[UILabel alloc] init];
    self.detail.font = [UIFont preferredFontForTextStyle:UIFontTextStyleFootnote];
    self.detail.textColor = UIColor.secondaryLabelColor;
    self.detail.numberOfLines = 0;

    UIButton *refresh = [UIButton buttonWithType:UIButtonTypeSystem];
    [refresh setTitle:@"Comprobar disponibilidad" forState:UIControlStateNormal];
    [refresh addTarget:self action:@selector(check) forControlEvents:UIControlEventTouchUpInside];
    self.verifyButton = [UIButton buttonWithType:UIButtonTypeSystem];
    [self.verifyButton setTitle:@"Probar huella" forState:UIControlStateNormal];
    [self.verifyButton addTarget:self action:@selector(verify) forControlEvents:UIControlEventTouchUpInside];
    self.verifyButton.hidden = YES;

    UIStackView *stack = [[UIStackView alloc] initWithArrangedSubviews:@[title, self.status, self.detail, refresh, self.verifyButton]];
    stack.axis = UILayoutConstraintAxisVertical;
    stack.alignment = UIStackViewAlignmentFill;
    stack.spacing = 18;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:stack];
    UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [stack.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:24],
        [stack.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-24],
        [stack.topAnchor constraintEqualToAnchor:safe.topAnchor constant:26],
    ]];
    [self check];
}

- (void)check
{
    if (self.attempt) {
        return;
    }
    NSDictionary *report = TouchIDReadinessReport();
    BOOL ready = [report[@"touch_id_ready"] boolValue];
    if (ready) {
        self.status.text = @"Touch ID disponible";
    } else if ([report[@"touch_id_enrollment_pending"] boolValue]) {
        self.status.text = @"Touch ID detectado. Falta registrar una huella.";
    } else if ([report[@"touch_id_detected"] boolValue]) {
        self.status.text = @"Touch ID detectado. La autenticación no está disponible.";
    } else {
        self.status.text = @"iOS no detecta Touch ID";
    }
    self.detail.text = [report[@"error_code"] isKindOfClass:NSNumber.class]
        ? [NSString stringWithFormat:@"%@ (%@)", report[@"error_domain"], report[@"error_code"]]
        : nil;
    self.verifyButton.hidden = !ready;
    NSLog(@"HakiOS Touch ID readiness: %@", report);
}

- (void)verify
{
    if (self.attempt) {
        return;
    }
    LAContext *context = [[LAContext alloc] init];
    context.localizedFallbackTitle = @"";
    if (![context canEvaluatePolicy:LAPolicyDeviceOwnerAuthenticationWithBiometrics error:NULL] ||
        context.biometryType != LABiometryTypeTouchID) {
        [context invalidate];
        [self check];
        return;
    }
    self.attempt = context;
    self.verifyButton.enabled = NO;
    [context evaluatePolicy:LAPolicyDeviceOwnerAuthenticationWithBiometrics
            localizedReason:@"Comprueba tu huella en este dispositivo"
                      reply:^(BOOL success, NSError *error) {
        dispatch_async(dispatch_get_main_queue(), ^{
            [self.attempt invalidate];
            self.attempt = nil;
            self.verifyButton.enabled = YES;
            self.status.text = success ? @"Huella verificada por iOS" : @"La huella no se verificó";
            self.detail.text = error ? [NSString stringWithFormat:@"%@ (%ld)", error.domain, (long)error.code] : nil;
        });
    }];
}
@end

@interface TouchIDTestApp : UIResponder <UIApplicationDelegate>
@property (nonatomic, strong) UIWindow *window;
@end

@implementation TouchIDTestApp
- (BOOL)application:(__unused UIApplication *)app didFinishLaunchingWithOptions:(__unused NSDictionary *)options
{
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.rootViewController = [[TouchIDTestController alloc] init];
    [self.window makeKeyAndVisible];
    return YES;
}
@end

int main(int argc, char **argv)
{
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(TouchIDTestApp.class));
    }
}
