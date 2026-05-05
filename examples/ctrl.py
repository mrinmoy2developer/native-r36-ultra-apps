import pygame
import sys

pygame.init()
pygame.mixer.init()
pygame.joystick.init()

screen = pygame.display.set_mode((720, 720))
font = pygame.font.Font("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 36)

# Open controller
joy = None
if pygame.joystick.get_count() > 0:
    joy = pygame.joystick.Joystick(0)
    joy.init()
    print(f"Joystick: {joy.get_name()}", file=open("/dev/tty1","w"))

last_input = "Press a button..."
clock = pygame.time.Clock()

while True:
    for event in pygame.event.get():
        if event.type == pygame.QUIT:
            pygame.quit(); sys.exit()
        elif event.type == pygame.JOYBUTTONDOWN:
            last_input = f"Button: {event.button}"
            if event.button == 9:  # Start to quit
                pygame.quit(); sys.exit()
        elif event.type == pygame.JOYAXISMOTION:
            if abs(event.value) > 0.3:  # deadzone
                last_input = f"Axis {event.axis}: {event.value:.2f}"
        elif event.type == pygame.JOYHATMOTION:
            last_input = f"DPad: {event.value}"

    screen.fill((0, 0, 50))
    text = font.render(last_input, True, (255, 255, 255))
    screen.blit(text, (50, 300))
    pygame.display.flip()
    clock.tick(60)
