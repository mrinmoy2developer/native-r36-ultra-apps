# Water Sort Puzzle

![Cover](cover.png)

## 🧩 Overview
Water Sort Puzzle is a relaxing and addictive logic game where the goal is to sort colored liquids into separate tubes. Each tube can hold multiple layers, and you can only pour liquid if the top colors match or the destination tube is empty.

It’s simple to learn but quickly becomes challenging as the number of tubes and colors increases. Perfect for short play sessions on handheld devices.

---

## 🎮 Gameplay

![Screenshot](screenshot.png)

- Select a tube to pick the top liquid layer  
- Pour into another tube if the move is valid  
- Group all identical colors into individual tubes  
- Complete the level when all tubes are sorted  

---

## ⚙️ Build Instructions
```bash
bash g++ -O3 -std=c++17 app.cpp -o app -lSDL2 -lSDL2_ttf -lSDL2_mixer -lm 
```
---

## 🕹️ Controls
- D-Pad: Navigate between tubes  
- A: Select / Pour  
- B: Undo (if implemented)  
- Start: Pause / Exit  

---

## 📦 Notes
- Native SDL2-based implementation  
- Designed for Linux handhelds (PortMaster compatible)  
- No external assets required beyond included files  

--
